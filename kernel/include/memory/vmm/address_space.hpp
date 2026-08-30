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
#include "memory/vmm/page_table.hpp"
#include "memory/vmm/tlb.hpp"
#include "memory/vmm/vma.hpp"

namespace kernel::memory {

    /// Nombre de zones qu'un espace peut decrire avant l'arrivee du tas.
    inline constexpr std::size_t DEFAULT_VMA_CAPACITY = 64;

    template <HardwarePaging Paging,
              typename VmaTable = StaticVmaTable<DEFAULT_VMA_CAPACITY>>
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
         * d'amorcage a bati : les traductions existantes restent valides, et il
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
         * a support physique est mappee immediatement. Une zone anonyme l'est
         * aussi pour l'instant ; l'allocation paresseuse viendra avec le
         * gestionnaire de fautes.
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
         * couper en deux, ce qui n'est pas encore gere et ne doit pas se faire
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

            const auto status =
                Paging::Protect(m_root, area->range.Start(), area->range.Length(),
                                attributes);
            if (status.IsError()) {
                return status;
            }

            area->attributes = attributes;
            Tlb::Shootdown(area->range);
            return {};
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

        /// Rend cet espace actif sur le coeur courant.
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
                return PopulateAnonymous(area);

            case BackingKind::File:
                // Le contenu viendrait d'un systeme de fichiers, que le VMM n'a
                // pas a connaitre : ce sera une affaire de MemoryBacking.
                return lib::Err(MemoryError::InvalidState);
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

        /// Demappe une zone, en liberant ses trames si elle les possede.
        void ReleaseArea(const VirtualMemoryArea& area) {
            if (area.IsGuard()) {
                return;
            }

            // Seule une zone anonyme possede ses trames. Liberer celles d'une
            // zone a support physique rendrait au gestionnaire des adresses qui
            // ne viennent pas de lui — un framebuffer, par exemple.
            const bool owns = area.backing.kind == BackingKind::Anonymous;
            UnmapPages(area.range.Start(), area.range.PageCount(), owns);
        }

        void UnmapPages(VirtualAddress start, std::uint64_t pages, bool free_frames) {
            for (std::uint64_t index = 0; index < pages; ++index) {
                const VirtualAddress address = start + index * Page::SIZE;

                if (free_frames) {
                    const auto physical = Paging::Translate(m_root, address);
                    if (physical.IsSome()) {
                        m_frames->FreePage(PhysicalPage::Containing(physical.Unwrap()));
                    }
                }
                (void)Paging::Unmap(m_root, address, Page::SIZE);
            }

            if (pages > 0) {
                Tlb::Shootdown(VirtualRange::FromLength(start, pages * Page::SIZE));
            }
        }

        PageTableRoot          m_root{};
        PhysicalMemoryManager* m_frames = nullptr;
        VmaTable               m_areas;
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
