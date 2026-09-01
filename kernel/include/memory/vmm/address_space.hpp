#pragma once

/**
 * @brief Espace d'adressage : tables de traduction et zones logiques reunies.
 *
 * ## Ce qu'il apporte au-dessus du backend
 *
 * Le backend sait poser une traduction ; il ne sait pas *ce que represente* une
 * plage, ni ou en trouver une de libre, ni qui possede les trames qu'elle
 * utilise. L'espace d'adressage tient ce registre — les VMA — et s'en sert pour
 * offrir une interface ou l'appelant n'a plus a fournir d'adresse physique.
 *
 * ## Qui possede quoi
 *
 * - Les *tables de traduction* appartiennent a l'espace : sa destruction les
 *   rend au gestionnaire physique.
 * - Les *trames* d'une zone anonyme lui appartiennent aussi : elles sont
 *   liberees au demappage.
 * - Les trames d'une zone a support physique — MMIO, framebuffer, tampon DMA
 *   fourni — ne lui appartiennent pas : elles sont demappees, jamais liberees.
 *
 * Confondre les deux derniers cas rendrait au gestionnaire physique des trames
 * qui ne viennent pas de lui, ou fuirait celles qui en viennent.
 *
 * ## Composition
 *
 * Le backend et le conteneur de zones sont des parametres de type : rien n'est
 * resolu a l'execution, et remplacer le tableau trie par un arbre d'intervalles
 * ne demandera pas de toucher a cette classe.
 */

#include <cstdint>

#include "kernel/memory.hpp"
#include "lib/option.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/zone.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "memory/vmm/hardware_paging.hpp"
#include "memory/vmm/page_fault.hpp"
#include "memory/vmm/page_table.hpp"
#include "memory/vmm/swap.hpp"
#include "memory/vmm/tlb.hpp"
#include "memory/vmm/vma.hpp"

namespace kernel::memory {

    /// Nombre de zones qu'un espace peut decrire avant l'arrivee du tas.
    inline constexpr std::size_t DEFAULT_VMA_CAPACITY = 64;

    /// Nombre de pages evincees qu'un espace peut suivre simultanement.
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
         * @brief Cree un espace vide, avec sa propre table racine.
         */
        MemoryStatus Initialise(PhysicalMemoryManager& frames) {
            if (m_ready) {
                return lib::Err(MemoryError::InvalidState);
            }

            const auto root = Paging::CreateRoot(frames);
            if (root.IsError()) {
                return lib::Err(root.Error());
            }

            m_root   = root.Value();
            m_frames = &frames;
            m_owns_root = true;
            m_ready  = true;
            m_areas.Clear();
            return {};
        }

        /**
         * @brief Reprend les tables deja actives au lieu d'en creer de neuves.
         *
         * C'est ainsi que le noyau prend possession de ce que le code
         * d'amorçage a bati : les traductions existantes restent valides, et il
         * n'y a aucun instant ou le processeur se retrouve sans tables.
         *
         * @post L'espace ne possede pas sa racine : la detruire liberait des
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
         * @brief Detruit l'espace : demappe ses zones, rend ses tables.
         *
         * Les zones a support physique sont demappees sans liberation : leurs
         * trames n'ont jamais appartenu a cet espace.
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
         * @brief Etablit une zone a l'adresse demandee.
         *
         * @param range      Plage virtuelle, alignee sur une page.
         * @param attributes Droits et type de memoire.
         * @param backing    Origine du contenu.
         * @param flags      Proprietes de la zone.
         *
         * Une zone de garde n'est jamais mappee : c'est tout son objet. Une zone
         * a support physique l'est immediatement, ses trames existant deja. Une
         * zone anonyme, elle, n'est mappee **que si** VmaFlag::Populated est
         * demande : sans lui, elle est declaree et rien de plus, et chaque page
         * n'existera qu'a partir du moment ou quelqu'un la touchera.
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
                // L'insertion doit etre annulee : laisser une zone declaree mais
                // non mappee ferait croire la plage occupee sans qu'elle le soit.
                (void)m_areas.Remove(range.Start());
                return populated;
            }

            return {};
        }

        /**
         * @brief Trouve une plage libre et y etablit une zone.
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
         * @brief Supprime la zone commencant a cette adresse.
         *
         * La zone entiere est retiree : demapper une partie demanderait de la
         * couper en deux, ce qui n'est pas encore gère et ne doit pas se faire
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

        /// Modifie les droits d'une zone entiere.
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
                // Une page de garde n'est pas mappee : il n'y a rien a proteger,
                // et le demander trahit une confusion sur son role.
                return lib::Err(MemoryError::InvalidState);
            }

            area->attributes = attributes;

            // Les droits poses dans les tables ne sont pas toujours ceux de la
            // zone : une zone en Copy-on-Write reste mappee sans ecriture, sans
            // quoi la duplication ne serait jamais declenchee.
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
         * @brief Tente de resoudre une faute de page.
         *
         * C'est ici que l'allocation paresseuse, le Copy-on-Write et le retour
         * d'une page evincee prennent effet. Une faute qui ne correspond a aucun
         * de ces trois cas est une vraie erreur, et l'appelant doit la traiter
         * comme telle.
         *
         * @returns NotMapped si aucune zone ne couvre l'adresse, PermissionDenied
         *          si l'acces est refuse par la zone elle-meme.
         *
         * @note La cause rapportee par le materiel sert au diagnostic, pas a la
         *       decision : c'est l'etat reel des tables qui tranche. RISC-V ne
         *       distingue pas une page absente d'un droit refuse, et se fier a sa
         *       cause rendrait le comportement dependant de l'architecture.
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
                // Une page de garde a pour seul role de fauter : la peupler
                // reviendrait a supprimer la protection qu'elle incarne.
                return lib::Err(MemoryError::PermissionDenied);
            }

            const VirtualAddress page = fault.address.AlignDown(Page::SIZE);

            // Une page evincee revient, quel que soit le type d'acces qui l'a
            // reclamee : son contenu doit etre la avant toute autre decision.
            const std::size_t swapped = FindSwapped(page);
            if (swapped != NO_SWAP_ENTRY) {
                return RestoreSwapped(area, page, swapped);
            }

            if (Paging::Translate(m_root, page).IsNone()) {
                return PopulatePage(area, page);
            }

            // La page est presente : seule une ecriture sur une zone en
            // Copy-on-Write a une suite legitime.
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
         * Les deux zones designent ensuite les **memes trames**, mappees en
         * lecture seule de part et d'autre. La premiere ecriture, d'un cote ou
         * de l'autre, faute : le gestionnaire duplique alors la seule page
         * touchee, et les deux zones divergent page par page.
         *
         * C'est le mecanisme d'un `fork` : il ne copie rien, il partage tout et
         * remet la copie a plus tard — et le plus tard n'arrive jamais pour les
         * pages qui ne sont que lues.
         *
         * @param source_start Debut exact de la zone a partager.
         * @param target       Plage ou etablir la seconde zone.
         *
         * @note Seules les pages **presentes** au moment du partage sont mises en
         *       commun. Une page encore paresseuse des deux cotes naitra
         *       independamment dans chacune — ce qui est correct pour un support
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

            // Copie par valeur, et non reference : l'insertion qui suit decale
            // les entrees de la table pour preserver leur ordre, et invaliderait
            // toute reference prise avant elle.
            const VirtualMemoryArea source = *found.Unwrap();
            if (source.range.Start() != source_start) {
                return lib::Err(MemoryError::InvalidRange);
            }
            if (!source.backing.OwnsFrames()) {
                // Partager un framebuffer en Copy-on-Write n'a pas de sens : ses
                // trames n'appartiennent a personne et ne se dupliquent pas.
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
            // cela, une ecriture de son cote modifierait des trames desormais
            // partagees, et la copie verrait le changement.
            //
            // La zone est retrouvee plutot que reutilisee : l'insertion vient
            // peut-etre de la deplacer dans la table.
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
                    continue;   // page encore paresseuse : rien a partager
                }

                const PhysicalPage frame = PhysicalPage::Containing(physical.Unwrap());
                const VirtualAddress to  = target.Start() + index * Page::SIZE;

                const auto mapped = Paging::Map(m_root, to, frame.Address(), Page::SIZE,
                                                copy.MappingAttributes(), *m_frames);
                if (mapped.IsError()) {
                    return mapped;
                }

                // Un detenteur de plus : la trame ne retournera a l'allocateur
                // qu'avec le dernier des deux.
                m_frames->Acquire(frame);
            }

            // Les deux cotes doivent perdre le droit d'ecrire, sans quoi l'un
            // d'eux modifierait en silence ce que l'autre croit posseder seul.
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

        /// Meme chose, en laissant l'espace choisir ou placer la copie.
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
        // EVICTION
        // ====================================================================

        /**
         * @brief Evince une page vers le peripherique d'echange.
         *
         * Le contenu part chez le backend, la traduction disparait, la trame
         * retourne a l'allocateur. La zone, elle, reste declaree : la prochaine
         * reference fautera, et le contenu reviendra.
         *
         * @returns NotSupported si l'espace n'a pas de peripherique d'echange —
         *          ce qui est le cas par defaut, `NoSwap` etant le backend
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
            if (!area.backing.OwnsFrames()) {
                // On ne peut pas evincer ce qu'on ne possede pas : les registres
                // d'un peripherique ne se rangent nulle part.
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

            // Une trame partagee ne peut pas etre evincee sans le consentement
            // des autres detenteurs, dont l'espace ne sait rien.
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

        /// Nombre de pages actuellement evincees.
        [[nodiscard]] std::size_t SwappedCount() const {
            std::size_t count = 0;
            for (const SwappedPage& entry : m_swapped) {
                count += entry.used ? 1 : 0;
            }
            return count;
        }

        /// Acces au peripherique d'echange, pour le configurer ou l'observer.
        [[nodiscard]] Swap&       SwapDevice() { return m_swap; }
        [[nodiscard]] const Swap& SwapDevice() const { return m_swap; }

        // ====================================================================
        // PROJECTION ANONYME
        // ====================================================================

        /**
         * @brief Reserve une plage anonyme, sans consommer de memoire.
         *
         * C'est le `mmap` anonyme : la plage existe, aucune trame n'est prise, et
         * chaque page naitra sous le gestionnaire de fautes. Reserver un
         * gigaoctet ne coute donc que l'entree de zone qui le decrit.
         *
         * @param flags Ajouter VmaFlag::Populated pour peupler immediatement.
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

        /// Libere une plage etablie par Mmap. Synonyme d'Unmap, pour la symetrie.
        MemoryStatus Munmap(VirtualAddress start) { return Unmap(start); }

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

        /// Rend cet espace actif sur le cœur courant.
        void Activate() {
            KERNEL_REQUIRE(m_ready, "AddressSpace : activation d'un espace non initialise");
            Paging::Activate(m_root);
        }

        /**
         * @brief Restreint la fenetre ou Map cherche des plages libres.
         *
         * Par defaut la moitie basse de l'espace canonique. Un espace noyau
         * voudra la moitie haute.
         */
        void SetSearchWindow(VirtualRange window) { m_window = window; }
        [[nodiscard]] VirtualRange SearchWindow() const { return m_window; }

    private:
        static constexpr std::size_t NO_SWAP_ENTRY = ~std::size_t{0};

        /// Fabrique la page manquante d'une zone, selon l'origine de son contenu.
        MemoryStatus PopulatePage(const VirtualMemoryArea& area, VirtualAddress page) {
            switch (area.backing.kind) {
            case BackingKind::Physical: {
                // Le support existe : il suffit de reposer la traduction perdue.
                const std::uint64_t offset = (page - area.range.Start());
                return Paging::Map(m_root, page, area.backing.physical + offset,
                                   Page::SIZE, area.attributes, *m_frames);
            }

            case BackingKind::Anonymous:
            case BackingKind::Shared:
            case BackingKind::CopyOnWrite:
                return AllocateAndMap(area, page);

            case BackingKind::File:
                return MapFromProvider(area, page);
            }

            return lib::Err(MemoryError::InvalidState);
        }

        /**
         * @brief Projette la trame que le support porte a ce decalage.
         *
         * Rien n'est copie : pour un tmpfs, la trame *est* le fichier. C'est ce
         * qui rend la projection d'un fichier en memoire gratuite — le cache de
         * pages et le contenu sont la meme chose.
         *
         * La reference prise est indispensable : la trame appartient au support
         * **et** a cet espace d'adressage, et le compteur du jalon 2 est ce qui
         * leur permet de la lacher dans n'importe quel ordre.
         */
        MemoryStatus MapFromProvider(const VirtualMemoryArea& area, VirtualAddress page) {
            if (area.backing.provider == nullptr) {
                return lib::Err(MemoryError::InvalidState);
            }

            const std::uint64_t offset =
                area.backing.offset + (page - area.range.Start());

            const auto frame = area.backing.provider->PageAt(offset);
            if (frame.IsNone()) {
                // Le support n'a rien a cet endroit — au-dela de la fin d'un
                // fichier, par exemple. La faute reste une erreur, plutot qu'une
                // page de zeros fabriquee en silence.
                return lib::Err(MemoryError::NotMapped);
            }

            m_frames->Acquire(frame.Unwrap());

            const auto status = Paging::Map(m_root, page, frame.Unwrap().Address(),
                                            Page::SIZE, area.MappingAttributes(), *m_frames);
            if (status.IsError()) {
                m_frames->ReleaseReference(frame.Unwrap());
                return status;
            }

            Tlb::Shootdown(VirtualRange::FromLength(page, Page::SIZE));
            return {};
        }

        /**
         * @brief Alloue une trame neuve, la met a zero et la mappe.
         *
         * Les droits poses sont ceux de la zone, **sans restriction**, y compris
         * pour une zone en Copy-on-Write : une trame qui vient d'etre allouee
         * n'a qu'un detenteur, et rien ne justifierait de la proteger contre une
         * duplication qui n'aurait personne a preserver.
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
         * @brief Resout une ecriture sur une page partagee en Copy-on-Write.
         *
         * Deux cas, et le compteur de references decide :
         *
         * - **Plusieurs detenteurs** : la page est dupliquee, et seul cet espace
         *   voit la nouvelle. L'ancienne perd une reference.
         * - **Un seul detenteur** : il n'y a plus personne a preserver. Copier
         *   serait du gaspillage ; le droit d'ecrire est simplement rendu.
         *
         * Ce second cas n'est pas une optimisation de detail : sans lui, une page
         * partagee puis abandonnee par tous sauf un serait recopiee à chaque
         * ecriture, indéfiniment.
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
            // traduction de celle-ci est sur le point d'etre remplacee.
            memcpy(DirectPointer<void>(fresh.Value().Address()),
                   DirectPointer<const void>(shared.Address()), Page::SIZE);

            (void)Paging::Unmap(m_root, page, Page::SIZE);

            const auto status = Paging::Map(m_root, page, fresh.Value().Address(),
                                            Page::SIZE, area.attributes, *m_frames);
            if (status.IsError()) {
                m_frames->ReleaseReference(fresh.Value());
                return status;
            }

            // Un detenteur de moins pour l'ancienne : si c'etait le dernier,
            // elle retourne a l'allocateur d'elle-meme.
            m_frames->ReleaseReference(shared);
            Tlb::Shootdown(VirtualRange::FromLength(page, Page::SIZE));
            return {};
        }

        // --- Suivi des pages evincees ---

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

        /// Fait revenir une page evincee et rend son jeton au backend.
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

        /// Abandonne les jetons des pages evincees d'une plage detruite.
        void DiscardSwapped(VirtualRange range) {
            for (SwappedPage& entry : m_swapped) {
                if (entry.used && range.Contains(entry.address)) {
                    m_swap.Discard(entry.slot);
                    entry = SwappedPage{};
                }
            }
        }

        /// Etablit les traductions d'une zone nouvellement declaree.
        MemoryStatus PopulateArea(const VirtualMemoryArea& area) {
            if (area.IsGuard()) {
                // Rien a mapper : toute reference doit fauter, c'est l'objet meme
                // d'une page de garde.
                return {};
            }

            switch (area.backing.kind) {
            case BackingKind::Physical:
                return Paging::Map(m_root, area.range.Start(), area.backing.physical,
                                   area.range.Length(), area.attributes, *m_frames);

            case BackingKind::Anonymous:
            case BackingKind::Shared:
            case BackingKind::CopyOnWrite:
                // Sans VmaFlag::Populated, la zone reste vide : ses pages
                // naitront une a une sous le gestionnaire de fautes.
                return area.IsEager() ? PopulateAnonymous(area) : MemoryStatus{};

            case BackingKind::File:
                // Une zone projetee est peuplee page par page sous le
                // gestionnaire de fautes : peupler d'avance obligerait a
                // parcourir tout le fichier, ce que personne n'a demande.
                return area.IsEager() ? PopulateFile(area) : MemoryStatus{};
            }

            return lib::Err(MemoryError::InvalidState);
        }

        /**
         * @brief Alloue et mappe les trames d'une zone anonyme.
         *
         * Les trames sont prises une a une plutot qu'en un bloc contigu : une
         * zone anonyme n'a aucun besoin de contiguite, et l'exiger echouerait
         * des que la memoire se fragmente.
         */
        MemoryStatus PopulateAnonymous(const VirtualMemoryArea& area) {
            const std::uint64_t pages = area.range.PageCount();

            for (std::uint64_t index = 0; index < pages; ++index) {
                const auto frame = m_frames->AllocatePage();
                if (frame.IsError()) {
                    // Rendre ce qui a deja ete pris : une zone a moitie mappee
                    // serait pire qu'aucune.
                    UnmapPages(area.range.Start(), index, true);
                    return lib::Err(frame.Error());
                }

                // Une page neuve doit etre nulle : sans cela, elle exposerait a
                // son nouveau proprietaire ce que le precedent y avait laisse.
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

        /// Projette toutes les pages d'une zone de fichier, pour VmaFlag::Populated.
        MemoryStatus PopulateFile(const VirtualMemoryArea& area) {
            const std::uint64_t pages = area.range.PageCount();

            for (std::uint64_t index = 0; index < pages; ++index) {
                const VirtualAddress page = area.range.Start() + index * Page::SIZE;
                const auto status = MapFromProvider(area, page);
                if (status.IsError()) {
                    UnmapPages(area.range.Start(), index, area.backing.OwnsFrames());
                    return status;
                }
            }
            return {};
        }

        /// Demappe une zone, en rendant ses trames si elle les possede.
        void ReleaseArea(const VirtualMemoryArea& area) {
            // Les pages evincees de cette zone n'ont plus de raison d'occuper le
            // peripherique d'echange : leurs jetons sont abandonnes ici, faute de
            // quoi ils fuiraient à chaque destruction d'espace.
            DiscardSwapped(area.range);

            if (area.IsGuard()) {
                return;
            }

            // Une zone a support physique ne possede pas ses trames : les rendre
            // remettrait en circulation des adresses qui ne viennent pas du
            // gestionnaire — un framebuffer, par exemple.
            UnmapPages(area.range.Start(), area.range.PageCount(),
                       area.backing.OwnsFrames());
        }

        /**
         * @brief Demappe des pages, et rend leurs trames si elles sont possedees.
         *
         * La restitution passe par le compteur de references et non par une
         * liberation directe : une trame partagee entre deux zones ne doit
         * retourner a l'allocateur qu'avec son dernier detenteur.
         */
        void UnmapPages(VirtualAddress start, std::uint64_t pages, bool release_frames) {
            for (std::uint64_t index = 0; index < pages; ++index) {
                const VirtualAddress address = start + index * Page::SIZE;

                if (release_frames) {
                    const auto physical = Paging::Translate(m_root, address);
                    if (physical.IsSome()) {
                        m_frames->ReleaseReference(
                            PhysicalPage::Containing(physical.Unwrap()));
                    }
                }
                (void)Paging::Unmap(m_root, address, Page::SIZE);
            }

            if (pages > 0) {
                Tlb::Shootdown(VirtualRange::FromLength(start, pages * Page::SIZE));
            }
        }

        /// Une page declaree mais absente, dont le contenu est chez le backend.
        struct SwappedPage {
            VirtualAddress address{};
            SwapSlot       slot{};
            bool           used = false;
        };

        PageTableRoot          m_root{};
        PhysicalMemoryManager* m_frames = nullptr;
        VmaTable               m_areas;
        Swap                   m_swap;
        SwappedPage            m_swapped[SwapCapacity]{};
        bool                   m_ready     = false;
        bool                   m_owns_root = false;

        /// Fenetre de recherche par defaut : la moitie basse canonique, hormis
        /// la premiere page — laissee non mappee pour que le dereferencement
        /// d'un pointeur nul faute plutot que de reussir.
        VirtualRange m_window = VirtualRange::FromBounds(
            VirtualAddress{Page::SIZE},
            VirtualAddress{VirtualAddress::LOW_MAXIMUM});

        mutable IrqSpinlock m_lock;
    };

} /* namespace kernel::memory */
