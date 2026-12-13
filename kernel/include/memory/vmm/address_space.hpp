#pragma once

/**
 * @brief Espace d'adressage : tables de traduction et zones logiques réunies.
 *
 * ## Ce qu'il apporte au-dessus du backend
 * Le backend sait poser une traduction ; il ne sait pas *ce que représente une
 * plage*, ni où en trouver une de libre, ni qui possède les trames qu'elle
 * utilise. L'espace d'adressage tient ce registre — les VMA — et s'en sert pour
 * offrir une interface où l'appelant n'a plus à fournir d'adresse physique.
 *
 * ## Qui possède quoi
 * - Les *tables de traduction* appartiennent à l'espace : sa destruction les
 *   rend au gestionnaire physique.
 * - Les *trames* d'une zone anonyme lui appartiennent aussi : elles sont
 *   libérées au démappage.
 * - Les trames d'une zone à support physique — MMIO, framebuffer, tampon DMA
 *   fourni — ne lui appartiennent pas : elles sont démappées, jamais libérées.
 *
 * Confondre les deux derniers cas rendrait au gestionnaire physique des trames
 * qui ne viennent pas de lui, ou fuirait celles qui en viennent.
 *
 * ## Composition
 * Le backend et le conteneur de zones sont des paramètres de type : rien n'est
 * résolu à l'exécution, et remplacer le tableau trié par un arbre d'intervalles
 * ne demandera pas de toucher à cette classe.
 */

#include <cstdint>

#include "kernel/memory.hpp"
#include "lib/option.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_medium.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/zone.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "memory/vmm/hardware_paging.hpp"
#include "memory/vmm/page_fault.hpp"
#include "memory/vmm/page_table.hpp"
#include "memory/vmm/shared_memory.hpp"
#include "memory/vmm/swap.hpp"
#include "memory/vmm/tlb.hpp"
#include "memory/vmm/vma.hpp"

namespace aura::kernel::memory {

    // Nombre de zones qu'un espace peut décrire avant l'arrivée du tas.
    inline constexpr std::size_t DEFAULT_VMA_CAPACITY = 64;

    // Nombre de pages évincées qu'un espace peut suivre simultanément.
    inline constexpr std::size_t DEFAULT_SWAP_CAPACITY = 32;

    template <HardwarePaging Paging,
              typename VmaTable = StaticVmaTable<DEFAULT_VMA_CAPACITY>,
              SwapBackend Swap  = NoSwap,
              std::size_t SwapCapacity = DEFAULT_SWAP_CAPACITY>
    class AddressSpace {
    public:
        using Tlb = TlbManager<Paging>;

        constexpr AddressSpace() = default;

        AddressSpace(const AddressSpace&)            = delete;
        AddressSpace& operator=(const AddressSpace&) = delete;

        // ====================================================================
        // CYCLE DE VIE
        // ====================================================================

        /**
         * @brief Crée un espace vide, avec sa propre table racine.
         */
        MemoryStatus Initialise(PhysicalMemoryManager& frames) {
            if (m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }

            const auto root = Paging::CreateRoot(frames);
            if (root.IsError()) {
                return lib::Err(root.Error());
            }

            m_root      = root.Value();
            m_frames    = &frames;
            m_owns_root = true;
            m_ready     = true;
            m_areas.Clear();
            return {};
        }

        /**
         * @brief Reprend les tables déjà actives au lieu d'en créer de neuves.
         * 
         * C'est ainsi que le noyau prend possession de ce que le code
         * d'amorçage a bâti : les traductions existantes restent valides, et il
         * n'y a aucun instant où le processeur se retrouve sans tables.
         * 
         * @post L'espace ne possède pas sa racine : la détruire libérerait des
         *       tables encore en service.
         */
        MemoryStatus AdoptCurrent(PhysicalMemoryManager& frames) {
            if (m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }

            const PageTableRoot root = Paging::CurrentRoot();
            if (root.IsNull()) {
                return lib::Err(MemoryError::InvalidState);
            }

            m_root      = root;
            m_frames    = &frames;
            m_owns_root = false;
            m_ready     = true;
            m_areas.Clear();
            return {};
        }

        /**
         * @brief Détruit l'espace : démappe ses zones, rend ses tables.
         * 
         * Les zones à support physique sont démappées sans libération : leurs
         * trames n'ont jamais appartenu à cet espace.
         */
        void Destroy() {
            if (!m_ready) {
                return;
            }

            const LockGuard guard(m_lock);

            while (m_areas.Count() > 0) {
                const VirtualMemoryArea area = m_areas.At(0);
                ReleaseArea(area);
                (void)m_areas.Remove(area.range.Start());
            }

            if (m_owns_root) {
                Paging::DestroyRoot(m_root, *m_frames);
            }

            m_root  = PageTableRoot{};
            m_ready = false;
        }

        // ====================================================================
        // ZONES
        // ====================================================================

        /**
         * @brief Établit une zone à l'adresse demandée.
         * 
         * @param range      Plage virtuelle, alignée sur une page.
         * @param attributes Droits et type de mémoire.
         * @param backing    Origine du contenu.
         * @param flags      Propriétés de la zone.
         * @param label      Étiquette d'identification/diagnostic.
         * 
         * Une zone de garde n'est jamais mappée : c'est tout son objet. Une zone
         * à support physique l'est immédiatement, ses trames existant déjà. Une
         * zone anonyme, elle, n'est mappée **que si** VmaFlag::Populated est
         * demandé : sans lui, elle est déclarée et rien de plus, et chaque page
         * n'existera qu'à partir du moment où quelqu'un la touchera.
         */
        MemoryStatus MapAt(VirtualRange range, MemoryAttributes attributes,
                           MemoryBacking backing, VmaFlag flags = VmaFlag::None,
                           const char* label = "") {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (range.IsEmpty() || !range.IsAlignedTo(Page::SIZE)) {
                return lib::Err(MemoryError::InvalidRange);
            }
            if (!range.Start().IsCanonical()) {
                return lib::Err(MemoryError::InvalidAddress);
            }

            const LockGuard guard(m_lock);

            VirtualMemoryArea area{};
            area.range      = range;
            area.attributes = attributes;
            area.backing    = backing;
            area.flags      = flags;
            area.label      = label;

            const auto inserted = m_areas.Insert(area);
            if (inserted.IsError()) {
                return inserted;
            }

            const auto populated = PopulateArea(area);
            if (populated.IsError()) {
                // L'insertion doit être annulée : laisser une zone déclarée mais
                // non mappée ferait croire la plage occupée sans qu'elle le soit.
                (void)m_areas.Remove(range.Start());
                return populated;
            }

            return {};
        }

        /**
         * @brief Trouve une plage libre et y établit une zone.
         * 
         * @returns La plage retenue.
         */
        MemoryResult<VirtualRange> Map(std::uint64_t length, MemoryAttributes attributes,
                                       MemoryBacking backing,
                                       std::uint64_t alignment = Page::SIZE,
                                       const char* label = "") {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }

            const std::uint64_t size = AlignUp(length, Page::SIZE);

            lib::Option<VirtualRange> found;
            {
                const LockGuard guard(m_lock);
                found = m_areas.FindFreeRange(m_window, size, alignment);
            }

            if (found.IsNone()) {
                return lib::Err(MemoryError::NoSpace);
            }

            const VirtualRange range = found.Unwrap();
            const auto status = MapAt(range, attributes, backing, VmaFlag::None, label);
            if (status.IsError()) {
                return lib::Err(status.Error());
            }
            return lib::Ok(range);
        }

        /**
         * @brief Supprime la zone commençant à cette adresse.
         * 
         * La zone entière est retirée : démapper une partie demanderait de la
         * couper en deux, ce qui n'est pas encore géré et ne doit pas se faire
         * en silence.
         */
        MemoryStatus Unmap(VirtualAddress start) {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }

            const LockGuard guard(m_lock);

            auto found = m_areas.Find(start);
            if (found.IsNone()) {
                return lib::Err(MemoryError::NotMapped);
            }

            const VirtualMemoryArea area = *found.Unwrap();
            if (area.range.Start() != start) {
                return lib::Err(MemoryError::InvalidRange);
            }

            ReleaseArea(area);
            return m_areas.Remove(start);
        }

        // Modifie les droits d'une zone entière.
        MemoryStatus Protect(VirtualAddress start, MemoryAttributes attributes) {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }

            const LockGuard guard(m_lock);

            auto found = m_areas.Find(start);
            if (found.IsNone()) {
                return lib::Err(MemoryError::NotMapped);
            }

            auto area = found.Unwrap();
            if (area->range.Start() != start) {
                return lib::Err(MemoryError::InvalidRange);
            }
            if (area->IsGuard()) {
                // Une page de garde n'est pas mappée : il n'y a rien à protéger,
                // et le demander trahit une confusion sur son rôle.
                return lib::Err(MemoryError::InvalidState);
            }

            area->attributes = attributes;

            // Les droits posés dans les tables ne sont pas toujours ceux de la
            // zone : une zone en Copy-on-Write reste mappée sans écriture, sans
            // quoi la duplication ne serait jamais déclenchée.
            const auto status =
                Paging::Protect(m_root, area->range.Start(), area->range.Length(),
                                area->MappingAttributes());
            if (status.IsError()) {
                return status;
            }
            Tlb::Shootdown(area->range);
            return {};
        }

        // ====================================================================
        // FAUTES DE PAGE
        // ====================================================================

        /**
         * @brief Tente de résoudre une faute de page.
         * 
         * C'est ici que l'allocation paresseuse, le Copy-on-Write et le retour
         * d'une page évincée prennent effet. Une faute qui ne correspond à aucun
         * de ces trois cas est une vraie erreur, et l'appelant doit la traiter
         * comme telle.
         * 
         * @returns NotMapped si aucune zone ne couvre l'adresse, PermissionDenied
         *          si l'accès est refusé par la zone elle-même.
         * 
         * @note La cause rapportée par le matériel sert au diagnostic, pas à la
         *       décision : c'est l'état réel des tables qui tranche. RISC-V ne
         *       distingue pas une page absente d'un droit refusé, et se fier à sa
         *       cause rendrait le comportement dépendant de l'architecture.
         */
        MemoryStatus HandleFault(const PageFault& fault) {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }

            const LockGuard guard(m_lock);

            auto found = m_areas.Find(fault.address);
            if (found.IsNone()) {
                return lib::Err(MemoryError::NotMapped);
            }

            VirtualMemoryArea& area = *found.Unwrap();
            if (area.IsGuard()) {
                // Une page de garde a pour seul rôle de fauter : la peupler
                // reviendrait à supprimer la protection qu'elle incarne.
                return lib::Err(MemoryError::PermissionDenied);
            }

            const VirtualAddress page = fault.address.AlignDown(Page::SIZE);

            // Une page évincée revient, quel que soit le type d'accès qui l'a
            // réclamée : son contenu doit être là avant toute autre décision.
            const std::size_t swapped = FindSwapped(page);
            if (swapped != NO_SWAP_ENTRY) {
                return RestoreSwapped(area, page, swapped);
            }

            if (Paging::Translate(m_root, page).IsNone()) {
                return PopulatePage(area, page);
            }

            // La page est présente : seule une écriture sur une zone en
            // Copy-on-Write a une suite légitime.
            if (fault.access == AccessType::Write &&
                area.backing.kind == BackingKind::CopyOnWrite) {
                return ResolveCopyOnWrite(area, page);
            }

            return lib::Err(MemoryError::PermissionDenied);
        }

        // ====================================================================
        // PARTAGE ET COPY-ON-WRITE
        // ====================================================================

        /**
         * @brief Duplique une zone en partage Copy-on-Write.
         * 
         * Les deux zones désignent ensuite les **mêmes trames**, mappées en
         * lecture seule de part et d'autre. La première écriture, d'un côté ou
         * de l'autre, faute : le gestionnaire duplique alors la seule page
         * touchée, et les deux zones divergent page par page.
         * 
         * C'est le mécanisme d'un `fork` : il ne copie rien, il partage tout et
         * remet la copie à plus tard — et le plus tard n'arrive jamais pour les
         * pages qui ne sont que lues.
         * 
         * @param source_start Début exact de la zone à partager.
         * @param target       Plage où établir la seconde zone.
         * 
         * @note Seules les pages **présentes** au moment du partage sont mises en
         *       commun. Une page encore paresseuse des deux côtés naîtra
         *       indépendamment dans chacune — ce qui est correct pour un support
         *       anonyme, dont toute page neuve est nulle.
         */
        MemoryStatus ShareAsCopyOnWrite(VirtualAddress source_start, VirtualRange target) {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }

            const LockGuard guard(m_lock);

            auto found = m_areas.Find(source_start);
            if (found.IsNone()) {
                return lib::Err(MemoryError::NotMapped);
            }

            // Copie par valeur, et non référence : l'insertion qui suit décale
            // les entrées de la table pour préserver leur ordre, et invaliderait
            // toute référence prise avant elle.
            const VirtualMemoryArea source = *found.Unwrap();
            if (source.range.Start() != source_start) {
                return lib::Err(MemoryError::InvalidRange);
            }
            if (!source.backing.OwnsFrames() ||
                source.backing.kind == BackingKind::Shared) {
                // Partager un framebuffer en Copy-on-Write n'a pas de sens : ses
                // trames n'appartiennent à personne et ne se dupliquent pas.
                // Une zone déjà partagée a un propriétaire stable ; la convertir
                // en Copy-on-Write exigerait de recopier son support page par
                // page, ce que ce chemin ne sait pas faire.
                return lib::Err(MemoryError::NotSupported);
            }
            if (target.PageCount() != source.range.PageCount()) {
                return lib::Err(MemoryError::InvalidRange);
            }

            VirtualMemoryArea copy{};
            copy.range      = target;
            copy.attributes = source.attributes;
            copy.backing    = MemoryBacking::CopyOnWrite();
            copy.flags      = source.flags;
            copy.label      = source.label;

            const auto inserted = m_areas.Insert(copy);
            if (inserted.IsError()) {
                return inserted;
            }

            // Le support de la source devient lui aussi Copy-on-Write : sans
            // cela, une écriture de son côté modifierait des trames désormais
            // partagées, et la copie verrait le changement.
            //
            // La zone est retrouvée plutôt que réutilisée : l'insertion vient
            // peut-être de la déplacer dans la table.
            auto again = m_areas.Find(source_start);
            if (again.IsNone()) {
                return lib::Err(MemoryError::NotMapped);
            }
            again.Unwrap()->backing = MemoryBacking::CopyOnWrite();

            const std::uint64_t pages = source.range.PageCount();
            for (std::uint64_t index = 0; index < pages; ++index) {
                const VirtualAddress from = source.range.Start() + index * Page::SIZE;
                const auto physical = Paging::Translate(m_root, from);
                if (physical.IsNone()) {
                    continue;
   // page encore paresseuse : rien à partager
                }
                const PhysicalPage frame = PhysicalPage::Containing(physical.Unwrap());
                const VirtualAddress to  = target.Start() + index * Page::SIZE;

                const auto mapped = Paging::Map(m_root, to, frame.Address(), Page::SIZE,
                                                copy.MappingAttributes(), *m_frames);
                if (mapped.IsError()) {
                    return mapped;
                }

                // Un détendeur de plus : la trame ne retournera à l'allocateur
                // qu'avec le dernier des deux.
                m_frames->Acquire(frame);
            }

            // Les deux côtés doivent perdre le droit d'écrire, sans quoi l'un
            // d'eux modifierait en silence ce que l'autre croit posséder seul.
            const auto protect = Paging::Protect(m_root, source.range.Start(),
                                                 source.range.Length(),
                                                 source.MappingAttributes());
            if (protect.IsError()) {
                return protect;
            }

            Tlb::Shootdown(source.range);
            Tlb::Shootdown(target);
            return {};
        }

        // Même chose, en laissant l'espace choisir où placer la copie.
        MemoryResult<VirtualRange> ShareAsCopyOnWrite(VirtualAddress source_start) {
            auto area = FindArea(source_start);
            if (area.IsNone()) {
                return lib::Err(MemoryError::NotMapped);
            }

            const std::uint64_t length = area.Unwrap()->range.Length();

            lib::Option<VirtualRange> target;
            {
                const LockGuard guard(m_lock);
                target = m_areas.FindFreeRange(m_window, length, Page::SIZE);
            }
            if (target.IsNone()) {
                return lib::Err(MemoryError::NoSpace);
            }

            const auto status = ShareAsCopyOnWrite(source_start, target.Unwrap());
            if (status.IsError()) {
                return lib::Err(status.Error());
            }
            return lib::Ok(target.Unwrap());
        }

        // ====================================================================
        // ÉVICTION
        // ====================================================================

        /**
         * @brief Évince une page vers le périphérique d'échange.
         * 
         * Le contenu part chez le backend, la traduction disparaît, la trame
         * retourne à l'allocateur. La zone, elle, reste déclarée : la prochaine
         * référence fautera, et le contenu reviendra.
         * 
         * @returns NotSupported si l'espace n'a pas de périphérique d'échange —
         *          ce qui est le cas par défaut, `NoSwap` étant le backend
         *          retenu tant qu'AuraOS n'a ni pilote de bloc ni fichiers.
         */
        MemoryStatus Evict(VirtualAddress address) {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }

            const LockGuard guard(m_lock);

            auto found = m_areas.Find(address);
            if (found.IsNone()) {
                return lib::Err(MemoryError::NotMapped);
            }

            const VirtualMemoryArea& area = *found.Unwrap();
            if (!area.backing.OwnsFrames() ||
                area.backing.kind == BackingKind::Shared) {
                // On ne peut pas évincer ce qu'on ne possède pas : les registres
                // d'un périphérique ne se rangent nulle part. Une zone partagée
                // a la même contrainte pour une autre raison : sa source reste
                // la référence, et évincer une page modifiée la ferait revenir
                // avec l'ancien contenu.
                return lib::Err(MemoryError::NotSupported);
            }

            const VirtualAddress page = address.AlignDown(Page::SIZE);
            const auto physical = Paging::Translate(m_root, page);
            if (physical.IsNone()) {
                return lib::Err(MemoryError::NotMapped);
            }

            const std::size_t entry = FreeSwapEntry();
            if (entry == NO_SWAP_ENTRY) {
                return lib::Err(MemoryError::NoSpace);
            }

            const PhysicalPage frame = PhysicalPage::Containing(physical.Unwrap());

            // Une trame partagée ne peut pas être évincée sans le consentement
            // des autres détenteurs, dont l'espace ne sait rien.
            if (m_frames->Metadata().References(frame) != 1) {
                return lib::Err(MemoryError::NotSupported);
            }

            const auto slot = m_swap.Store(DirectPointer<const void>(frame.Address()));
            if (slot.IsError()) {
                return lib::Err(slot.Error());
            }

            m_swapped[entry] = SwappedPage{page, slot.Value(), true};

            (void)Paging::Unmap(m_root, page, Page::SIZE);
            m_frames->ReleaseReference(frame);
            Tlb::Shootdown(VirtualRange::FromLength(page, Page::SIZE));
            return {};
        }

        // Nombre de pages actuellement évincées.
        [[nodiscard]] std::size_t SwappedCount() const {
            std::size_t count = 0;
            for (const SwappedPage& entry : m_swapped) {
                count += entry.used ? 1 : 0;
            }
            return count;
        }

        // Accès au périphérique d'échange, pour le configurer ou l'observer.
        [[nodiscard]] Swap&
       SwapDevice() { return m_swap; }
        [[nodiscard]] const Swap& SwapDevice() const { return m_swap; }

        // ====================================================================
        // PROJECTION ANONYME
        // ====================================================================

        /**
         * @brief Réserve une plage anonyme, sans consommer de mémoire.
         * 
         * C'est le `mmap` anonyme : la plage existe, aucune trame n'est prise, et
         * chaque page naîtra sous le gestionnaire de fautes. Réserver un
         * gigaoctet ne coûte donc que l'entrée de zone qui le décrit.
         * 
         * @param flags Ajouter VmaFlag::Populated pour peupler immédiatement.
         */
        MemoryResult<VirtualRange> Mmap(std::uint64_t length, MemoryAttributes attributes,
                                        VmaFlag flags = VmaFlag::None,
                                        const char* label = "mmap") {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }

            const std::uint64_t size = AlignUp(length, Page::SIZE);

            lib::Option<VirtualRange> found;
            {
                const LockGuard guard(m_lock);
                found = m_areas.FindFreeRange(m_window, size, Page::SIZE);
            }
            if (found.IsNone()) {
                return lib::Err(MemoryError::NoSpace);
            }

            const VirtualRange range = found.Unwrap();
            const auto status =
                MapAt(range, attributes, MemoryBacking::Anonymous(), flags, label);
            if (status.IsError()) {
                return lib::Err(status.Error());
            }
            return lib::Ok(range);
        }

        // Libère une plage établie par Mmap. Synonyme d'Unmap, pour la symétrie.
        MemoryStatus Munmap(VirtualAddress start) { return Unmap(start); }

        // ====================================================================
        // MÉMOIRE PARTAGÉE
        // ====================================================================

        /**
         * @brief Projette une plage d'un objet partagé à une adresse choisie.
         *
         * Les pages ne sont pas copiées : chaque faute retrouve la trame de
         * l'objet et en prend une référence. Une écriture d'un espace est donc
         * vue par tous les autres — c'est l'objet du partage.
         *
         * @param memory Objet propriétaire, qui doit survivre à la zone.
         * @param range  Plage virtuelle alignée sur une page.
         * @param flags  `Populated` mappe immédiatement ; sans lui, les pages
         *               naissent à la première faute. Une page partagée n'est
         *               jamais fabriquée : elle existe déjà dans l'objet.
         *
         * @returns `InvalidRange` si la plage dépasse la taille de l'objet.
         */
        MemoryStatus MapSharedAt(SharedMemory& memory, VirtualRange range,
                                 MemoryAttributes attributes,
                                 VmaFlag flags = VmaFlag::None,
                                 const char* label = "shared") {
            if (range.IsEmpty() || !range.IsAlignedTo(Page::SIZE)) {
                return lib::Err(MemoryError::InvalidRange);
            }
            if (range.PageCount() > memory.PageCount()) {
                return lib::Err(MemoryError::InvalidRange);
            }
            return MapAt(range, attributes, MemoryBacking::Shared(memory), flags, label);
        }

        /**
         * @brief Projette `length` octets d'un objet partagé dans une plage libre.
         * @returns La plage retenue.
         */
        MemoryResult<VirtualRange> MapShared(SharedMemory& memory, std::uint64_t length,
                                             MemoryAttributes attributes,
                                             VmaFlag flags = VmaFlag::None,
                                             const char* label = "shared") {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (length == 0 || length > memory.Bytes()) {
                return lib::Err(MemoryError::InvalidRange);
            }

            const std::uint64_t size = AlignUp(length, Page::SIZE);
            lib::Option<VirtualRange> found;
            {
                const LockGuard guard(m_lock);
                found = m_areas.FindFreeRange(m_window, size, Page::SIZE);
            }
            if (found.IsNone()) {
                return lib::Err(MemoryError::NoSpace);
            }

            const auto status = MapSharedAt(memory, found.Unwrap(), attributes, flags, label);
            if (status.IsError()) {
                return lib::Err(status.Error());
            }
            return lib::Ok(found.Unwrap());
        }

        // ====================================================================
        // MÉMOIRE FIXE
        // ====================================================================

        /**
         * @brief Projette une plage d'un support fixe.
         *
         * Le support décrit ses droits et sa nature ; l'espace en déduit les
         * attributs de la MMU. C'est le chemin d'une ROM, d'une NVRAM, d'une
         * fenêtre MMIO ou d'une mémoire persistante — pas celui d'une page
         * anonyme, qui doit rester allouable et copiable.
         *
         * @param medium Support source. Il doit survivre à la zone.
         * @param range  Plage virtuelle, dans les bornes du support.
         *
         * @returns `PermissionDenied` si le support n'autorise aucun accès,
         *          `InvalidAlignment` si son adresse physique n'est pas alignée.
         */
        MemoryStatus MapMediumAt(const MemoryMedium& medium, VirtualRange range,
                                 Privilege privilege = Privilege::Kernel,
                                 const char* label = "medium") {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (range.IsEmpty() || !range.IsAlignedTo(Page::SIZE)) {
                return lib::Err(MemoryError::InvalidRange);
            }
            if (!medium.Range().Start().IsAlignedTo(Page::SIZE)) {
                return lib::Err(MemoryError::InvalidAlignment);
            }
            if (range.Length() > medium.Range().Length()) {
                return lib::Err(MemoryError::InvalidRange);
            }
            if (medium.Traits().access == MediumAccess::None) {
                return lib::Err(MemoryError::PermissionDenied);
            }

            return MapAt(range, AttributesForMedium(medium, privilege),
                         MemoryBacking::Fixed(medium.Range().Start()),
                         VmaFlag::Populated, label);
        }

        /**
         * @brief Projette un support fixe dans une plage libre.
         * @returns La plage retenue.
         */
        MemoryResult<VirtualRange> MapMedium(const MemoryMedium& medium,
                                             std::uint64_t length,
                                             Privilege privilege = Privilege::Kernel,
                                             const char* label = "medium") {
            if (!m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (length == 0 || length > medium.Range().Length()) {
                return lib::Err(MemoryError::InvalidRange);
            }

            const std::uint64_t size = AlignUp(length, Page::SIZE);
            lib::Option<VirtualRange> found;
            {
                const LockGuard guard(m_lock);
                found = m_areas.FindFreeRange(m_window, size, Page::SIZE);
            }
            if (found.IsNone()) {
                return lib::Err(MemoryError::NoSpace);
            }

            const auto status =
                MapMediumAt(medium, found.Unwrap(), privilege, label);
            if (status.IsError()) {
                return lib::Err(status.Error());
            }
            return lib::Ok(found.Unwrap());
        }

        // ====================================================================
        // INTERROGATION
        // ====================================================================

        [[nodiscard]] lib::Option<PhysicalAddress> Translate(VirtualAddress address) {
            if (!m_ready) {
                return lib::NONE;
            }
            return Paging::Translate(m_root, address);
        }

        [[nodiscard]] lib::Option<lib::RefMut<VirtualMemoryArea>> FindArea(
            VirtualAddress address) {
            const LockGuard guard(m_lock);
            return m_areas.Find(address);
        }

        [[nodiscard]] lib::Option<VirtualRange> FindFreeRange(std::uint64_t length,
                                                              std::uint64_t alignment) {
            const LockGuard guard(m_lock);
            return m_areas.FindFreeRange(m_window, AlignUp(length, Page::SIZE), alignment);
        }

        [[nodiscard]] std::size_t AreaCount() const { return m_areas.Count(); }
        [[nodiscard]] PageTableRoot Root() const { return m_root; }
        [[nodiscard]] bool IsReady() const { return m_ready; }

        // Rend cet espace actif sur le cœur courant.
        void Activate() {
            KERNEL_REQUIRE(m_ready, "AddressSpace : activation d'un espace non initialisé");
            Paging::Activate(m_root);
        }

        /**
         * @brief Restreint la fenêtre où Map cherche des plages libres.
         * 
         * Par défaut la moitié basse de l'espace canonique. Un espace noyau
         * voudra la moitié haute.
         */
        void SetSearchWindow(VirtualRange window) { m_window = window; }
        [[nodiscard]] VirtualRange SearchWindow() const { return m_window; }

    private:
        static constexpr std::size_t NO_SWAP_ENTRY = ~std::size_t{0};

        // Fabrique la page manquante d'une zone, selon l'origine de son contenu.
        MemoryStatus PopulatePage(const VirtualMemoryArea& area, VirtualAddress page) {
            switch (area.backing.kind) {
            case BackingKind::Physical: {
                // Le support existe : il suffit de reposer la traduction perdue.
                const std::uint64_t offset = (page - area.range.Start());
                return Paging::Map(m_root, page, area.backing.physical + offset,
                                   Page::SIZE, area.attributes, *m_frames);
            }

            case BackingKind::Anonymous:
            case BackingKind::CopyOnWrite:
                return AllocateAndMap(area, page);

            case BackingKind::Shared:
                return MapSharedPage(area, page);

            case BackingKind::File:
                return MapFromProvider(area, page);
            }

            return lib::Err(MemoryError::InvalidState);
        }

        /**
         * @brief Projette la trame que le support porte à ce décalage.
         * 
         * Rien n'est copié : pour un tmpfs, la trame *est* le fichier. C'est ce
         * qui rend la projection d'un fichier en mémoire gratuite — le cache de
         * pages et le contenu sont la même chose.
         * 
         * La référence prise est indispensable : la trame appartient au support
         * **et** à cet espace d'adressage, et le compteur du jalon 2 est ce qui
         * leur permet de la lâcher dans n'importe quel ordre.
         */
        MemoryStatus MapFromProvider(const VirtualMemoryArea& area, VirtualAddress page,
                                     bool invalidate = true) {
            if (area.backing.provider == nullptr) {
                return lib::Err(MemoryError::InvalidState);
            }

            const std::uint64_t offset =
                area.backing.offset + (page - area.range.Start());

            const auto frame = area.backing.provider->PageAt(offset);
            if (frame.IsNone()) {
                // Le support n'a rien à cet endroit — au-delà de la fin d'un
                // fichier, par exemple. La faute reste une erreur, plutôt qu'une
                // page de zéros fabriquée en silence.
                return lib::Err(MemoryError::NotMapped);
            }

            m_frames->Acquire(frame.Unwrap());

            const auto status = Paging::Map(m_root, page, frame.Unwrap().Address(),
                                            Page::SIZE, area.MappingAttributes(), *m_frames);
            if (status.IsError()) {
                m_frames->ReleaseReference(frame.Unwrap());
                return status;
            }

            if (invalidate) {
                Tlb::Shootdown(VirtualRange::FromLength(page, Page::SIZE));
            }
            return {};
        }

        /**
         * @brief Projette la trame que l'objet partagé porte à ce décalage.
         *
         * Aucune allocation : la trame existe déjà et appartient à l'objet. La
         * référence prise est ce qui permet à l'objet et à la zone de disparaître
         * dans n'importe quel ordre, tant que le dernier détenteur rend la trame.
         */
        MemoryStatus MapSharedPage(const VirtualMemoryArea& area, VirtualAddress page,
                                   bool invalidate = true) {
            if (area.backing.shared == nullptr) {
                return lib::Err(MemoryError::InvalidState);
            }

            const std::uint64_t offset =
                area.backing.offset + (page - area.range.Start());
            const auto frame = area.backing.shared->PageAt(offset);
            if (frame.IsNone()) {
                return lib::Err(MemoryError::NotMapped);
            }

            m_frames->Acquire(frame.Unwrap());

            const auto status = Paging::Map(m_root, page, frame.Unwrap().Address(),
                                            Page::SIZE, area.MappingAttributes(),
                                            *m_frames);
            if (status.IsError()) {
                m_frames->ReleaseReference(frame.Unwrap());
                return status;
            }

            if (invalidate) {
                Tlb::Shootdown(VirtualRange::FromLength(page, Page::SIZE));
            }
            return {};
        }

        /**
         * @brief Alloue une trame neuve, la met à zéro et la mappe.
         * 
         * Les droits posés sont ceux de la zone, **sans restriction**, y compris
         * pour une zone en Copy-on-Write : une trame qui vient d'être allouée
         * n'a qu'un détenteur, et rien ne justifierait de la protéger contre une
         * duplication qui n'aurait personne à préserver.
         */
        MemoryStatus AllocateAndMap(const VirtualMemoryArea& area, VirtualAddress page) {
            const auto frame = m_frames->AllocatePage();
            if (frame.IsError()) {
                return lib::Err(frame.Error());
            }

            memset(DirectPointer<void>(frame.Value().Address()), 0, Page::SIZE);

            const auto status = Paging::Map(m_root, page, frame.Value().Address(),
                                            Page::SIZE, area.attributes, *m_frames);
            if (status.IsError()) {
                m_frames->ReleaseReference(frame.Value());
                return status;
            }

            Tlb::Shootdown(VirtualRange::FromLength(page, Page::SIZE));
            return {};
        }

        /**
         * @brief Résout une écriture sur une page partagée en Copy-on-Write.
         * 
         * Deux cas, et le compteur de références décide :
         * 
         * - **Plusieurs détenteurs** : la page est dupliquée, et seul cet espace
         *   voit la nouvelle. L'ancienne perd une référence.
         * - **Un seul détenteur** : il n'y a plus personne à préserver. Copier
         *   serait du gaspillage ; le droit d'écrire est simplement rendu.
         * 
         * Ce second cas n'est pas une optimisation de détail : sans lui, une page
         * partagée puis abandonnée par tous sauf un serait recopiée à chaque
         * écriture, indéfiniment.
         */
        MemoryStatus ResolveCopyOnWrite(const VirtualMemoryArea& area,
                                        VirtualAddress page) {
            const auto physical = Paging::Translate(m_root, page);
            if (physical.IsNone()) {
                return lib::Err(MemoryError::NotMapped);
            }

            const PhysicalPage shared = PhysicalPage::Containing(physical.Unwrap());

            if (m_frames->Metadata().References(shared) == 1) {
                const auto status =
                    Paging::Protect(m_root, page, Page::SIZE, area.attributes);
                if (status.IsError()) {
                    return status;
                }
                Tlb::Shootdown(VirtualRange::FromLength(page, Page::SIZE));
                return {};
            }

            const auto fresh = m_frames->AllocatePage();
            if (fresh.IsError()) {
                return lib::Err(fresh.Error());
            }

            // La copie passe par la projection directe et non par `page` : la
            // traduction de celle-ci est sur le point d'être remplacée.
            memcpy(DirectPointer<void>(fresh.Value().Address()),
                   DirectPointer<const void>(shared.Address()), Page::SIZE);

            (void)Paging::Unmap(m_root, page, Page::SIZE);

            const auto status = Paging::Map(m_root, page, fresh.Value().Address(),
                                            Page::SIZE, area.attributes, *m_frames);
            if (status.IsError()) {
                m_frames->ReleaseReference(fresh.Value());
                return status;
            }

            // Un détenteur de moins pour l'ancienne : si c'était le dernier,
            // elle retourne à l'allocateur d'elle-même.
            m_frames->ReleaseReference(shared);
            Tlb::Shootdown(VirtualRange::FromLength(page, Page::SIZE));
            return {};
        }

        // --- Suivi des pages évincées ---
        [[nodiscard]] std::size_t FindSwapped(VirtualAddress page) const {
            for (std::size_t index = 0; index < SwapCapacity; ++index) {
                if (m_swapped[index].used && m_swapped[index].address == page) {
                    return index;
                }
            }
            return NO_SWAP_ENTRY;
        }

        [[nodiscard]] std::size_t FreeSwapEntry() const {
            for (std::size_t index = 0; index < SwapCapacity; ++index) {
                if (!m_swapped[index].used) {
                    return index;
                }
            }
            return NO_SWAP_ENTRY;
        }

        // Fait revenir une page évincée et rend son jeton au backend.
        MemoryStatus RestoreSwapped(const VirtualMemoryArea& area, VirtualAddress page,
                                    std::size_t entry) {
            const auto frame = m_frames->AllocatePage();
            if (frame.IsError()) {
                return lib::Err(frame.Error());
            }

            const auto loaded =
                m_swap.Load(m_swapped[entry].slot, DirectPointer<void>(frame.Value().Address()));
            if (loaded.IsError()) {
                m_frames->ReleaseReference(frame.Value());
                return loaded;
            }

            const auto status = Paging::Map(m_root, page, frame.Value().Address(),
                                            Page::SIZE, area.attributes, *m_frames);
            if (status.IsError()) {
                m_frames->ReleaseReference(frame.Value());
                return status;
            }

            m_swap.Discard(m_swapped[entry].slot);
            m_swapped[entry] = SwappedPage{};

            Tlb::Shootdown(VirtualRange::FromLength(page, Page::SIZE));
            return {};
        }

        // Abandonne les jetons des pages évincées d'une plage détruite.
        void DiscardSwapped(VirtualRange range) {
            for (SwappedPage& entry : m_swapped) {
                if (entry.used && range.Contains(entry.address)) {
                    m_swap.Discard(entry.slot);
                    entry = SwappedPage{};
                }
            }
        }

        // Établit les traductions d'une zone nouvellement déclarée.
        MemoryStatus PopulateArea(const VirtualMemoryArea& area) {
            if (area.IsGuard()) {
                // Rien à mapper : toute référence doit fauter, c'est l'objet même
                // d'une page de garde.
                return {};
            }

            switch (area.backing.kind) {
            case BackingKind::Physical:
                return Paging::Map(m_root, area.range.Start(), area.backing.physical,
                                   area.range.Length(), area.attributes, *m_frames);

            case BackingKind::Anonymous:
            case BackingKind::CopyOnWrite:
                // Sans VmaFlag::Populated, la zone reste vide : ses pages
                // naîtront une à une sous le gestionnaire de fautes.
                return area.IsEager() ? PopulateAnonymous(area) : MemoryStatus{};
            case BackingKind::Shared:
                // Les trames appartiennent à l'objet partagé : les mapper
                // d'avance ne les fabrique pas, il les référence.
                return area.IsEager() ? PopulateShared(area) : MemoryStatus{};
            case BackingKind::File:
                // Une zone projetée est peuplée page par page sous le
                // gestionnaire de fautes : peupler d'avance obligerait à
                // parcourir tout le fichier, ce que personne n'a demandé.
                return area.IsEager() ? PopulateFile(area) : MemoryStatus{};
            }

            return lib::Err(MemoryError::InvalidState);
        }

        /**
         * @brief Alloue et mappe les trames d'une zone anonyme.
         * 
         * Les trames sont prises une à une plutôt qu'en un bloc contigu : une
         * zone anonyme n'a aucun besoin de contiguïté, et l'exiger échouerait
         * dès que la mémoire se fragmente.
         */
        MemoryStatus PopulateAnonymous(const VirtualMemoryArea& area) {
            const std::uint64_t pages = area.range.PageCount();

            for (std::uint64_t index = 0; index < pages; ++index) {
                const auto frame = m_frames->AllocatePage();
                if (frame.IsError()) {
                    // Rendre ce qui a déjà été pris : une zone à moitié mappée
                    // serait pire qu'aucune.
                    UnmapPages(area.range.Start(), index, true);
                    return lib::Err(frame.Error());
                }

                // Une page neuve doit être nulle : sans cela, elle exposerait à
                // son nouveau propriétaire ce que le précédent y avait laissé.
                memset(DirectPointer<void>(frame.Value().Address()), 0, Page::SIZE);
                const VirtualAddress address = area.range.Start() + index * Page::SIZE;
                const auto status = Paging::Map(m_root, address, frame.Value().Address(),
                                                Page::SIZE, area.attributes, *m_frames);
                if (status.IsError()) {
                    m_frames->FreePage(frame.Value());
                    UnmapPages(area.range.Start(), index, true);
                    return status;
                }
            }

            return {};
        }

        /// Projette toutes les pages d'une zone partagée, pour VmaFlag::Populated.
        MemoryStatus PopulateShared(const VirtualMemoryArea& area) {
            const std::uint64_t pages = area.range.PageCount();

            for (std::uint64_t index = 0; index < pages; ++index) {
                const VirtualAddress page = area.range.Start() + index * Page::SIZE;
                // Une seule invalidation pour toute la zone : sur SMP, chaque
                // Shootdown par page est une interruption inter-processeur.
                const auto status = MapSharedPage(area, page, false);
                if (status.IsError()) {
                    // Les pages déjà projetées ont pris une référence ; les
                    // rendre est indispensable avant d'abandonner la zone.
                    UnmapPages(area.range.Start(), index, true);
                    return status;
                }
            }
            Tlb::Shootdown(area.range);
            return {};
        }

        // Projette toutes les pages d'une zone de fichier, pour VmaFlag::Populated.
        MemoryStatus PopulateFile(const VirtualMemoryArea& area) {
            const std::uint64_t pages = area.range.PageCount();

            for (std::uint64_t index = 0; index < pages; ++index) {
                const VirtualAddress page = area.range.Start() + index * Page::SIZE;
                const auto status = MapFromProvider(area, page, false);
                if (status.IsError()) {
                    UnmapPages(area.range.Start(), index, area.backing.OwnsFrames());
                    return status;
                }
            }
            Tlb::Shootdown(area.range);
            return {};
        }

        // Démappe une zone, en rendant ses trames si elle les possède.
        void ReleaseArea(const VirtualMemoryArea& area) {
            // Les pages évincées de cette zone n'ont plus de raison d'occuper le
            // périphérique d'échange : leurs jetons sont abandonnés ici, faute de
            // quoi ils fuiraient à chaque destruction d'espace.
            DiscardSwapped(area.range);
            if (area.IsGuard()) {
                return;
            }

            // Une zone à support physique ne possède pas ses trames : les rendre
            // remettrait en circulation des adresses qui ne viennent pas du
            // gestionnaire — un framebuffer, par exemple.
            UnmapPages(area.range.Start(), area.range.PageCount(),
                       area.backing.OwnsFrames());
        }

        /**
         * @brief Démappe des pages, et rend leurs trames si elles sont possédées.
         * 
         * La restitution passe par le compteur de références et non par une
         * libération directe : une trame partagée entre deux zones ne doit
         * retourner à l'allocateur qu'avec son dernier détenteur.
         */
        void UnmapPages(VirtualAddress start, std::uint64_t pages, bool release_frames) {
            if (pages == 0) {
                return;
            }

            if (release_frames) {
                for (std::uint64_t index = 0; index < pages; ++index) {
                    const auto physical = Paging::Translate(m_root, start + index * Page::SIZE);
                    if (physical.IsSome()) {
                        m_frames->ReleaseReference(
                            PhysicalPage::Containing(physical.Unwrap()));
                    }
                }
            }

            // Un seul démappage pour toute la plage, et non page par page : une
            // zone à support physique est projetée en blocs de 2 Mio ou 1 Gio
            // dès que l'alignement le permet, et le parcoureur refuse — à juste
            // titre — de retirer un bloc entier pour une demande de 4 Kio. Page
            // par page, chaque refus passait inaperçu, et la zone quittait la
            // table en laissant ses traductions actives derrière elle.
            //
            // Les appelants démappent toujours depuis le début d'une zone, sur
            // sa longueur ou sur un préfixe peuplé page à page : aucun bloc ne
            // peut déborder la plage. Si cela arrivait, continuer laisserait une
            // traduction périmée — mieux vaut s'arrêter là.
            const auto unmapped = Paging::Unmap(m_root, start, pages * Page::SIZE);
            KERNEL_REQUIRE(unmapped.IsOk(),
                           "AddressSpace : démappage incomplet, des traductions resteraient actives");

            Tlb::Shootdown(VirtualRange::FromLength(start, pages * Page::SIZE));
        }

        // Une page déclarée mais absente, dont le contenu est chez le backend.
        struct SwappedPage {
            VirtualAddress address{};
            SwapSlot
       slot{};
            bool
           used = false;
        };

        PageTableRoot
          m_root{};
        PhysicalMemoryManager* m_frames = nullptr;
        VmaTable
               m_areas;
        Swap
                   m_swap;
        SwappedPage
            m_swapped[SwapCapacity]{};
        bool
                   m_ready     = false;
        bool
                   m_owns_root = false;

        // Fenêtre de recherche par défaut : la moitié basse canonique, hormis
        // la première page — laissée non mappée pour que le déréférencement
        // d'un pointeur nul faute plutôt que de réussir.
        VirtualRange m_window = VirtualRange::FromBounds(
            VirtualAddress{Page::SIZE},
            VirtualAddress{VirtualAddress::LOW_MAXIMUM});

        mutable IrqSpinlock m_lock;
    };

} /* namespace aura::kernel::memory */