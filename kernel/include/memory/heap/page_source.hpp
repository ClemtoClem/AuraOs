#pragma once

/**
 * @brief Source de pages pour les allocateurs de haut niveau.
 *
 * ## Pourquoi une abstraction
 * Un slab a besoin de pages, sans avoir à savoir d'où elles viennent. Les faire
 * venir directement du gestionnaire physique convient tant que le noyau
 * s'exécute en adressage direct ; le jour où il faudra les prendre dans une
 * plage virtuelle dédiée — pour isoler le tas, ou le faire grandir sans
 * contiguïté physique — seule cette couche changera.
 *
 * C'est aussi le point où se branchera le cache par cœur du jalon 5 : une
 * source qui sert depuis une réserve locale avant de retomber sur la source
 * globale, sans que le slab ne s'en aperçoive.
 */

#include <concepts>
#include <cstddef>

#include "arch/current_paging.hpp"
#include "lib/option.hpp"
#include "memory/core/page.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/page_table.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Ce que tout fournisseur de pages doit savoir faire.
     *
     * Les pages rendues sont alignées sur PAGE_SIZE et directement
     * déréférençables. La libération exige de rendre le même nombre de pages
     * que celui obtenu.
     */
    template <typename T>
    concept PageSource = requires(T& source, void* pointer, std::size_t pages) {
        { source.AllocatePages(pages) } -> std::same_as<lib::Option<void*>>;
        { source.FreePages(pointer, pages) } -> std::same_as<void>;
    };

    /**
     * @brief Source servant depuis le gestionnaire de mémoire physique.
     *
     * Les trames sont converties en pointeurs par le mappage direct. Tant que le
     * noyau est en adressage identité, la conversion ne coûte rien.
     */
    class PhysicalPageSource {
    public:
        constexpr PhysicalPageSource() = default;

        explicit PhysicalPageSource(aura::kernel::memory::PhysicalMemoryManager& frames)
            : m_frames(&frames) {}

        void Bind(aura::kernel::memory::PhysicalMemoryManager& frames) { m_frames = &frames; }
        [[nodiscard]] bool IsReady() const { return m_frames != nullptr; }

        [[nodiscard]] lib::Option<void*> AllocatePages(std::size_t pages) {
            if (m_frames == nullptr || pages == 0) {
                return lib::NONE;
            }

            const auto frame = m_frames->AllocatePages(pages);
            if (frame.IsError()) {
                return lib::NONE;
            }
            return lib::Some{DirectPointer<void>(frame.Value().Address())};
        }

        void FreePages(void* pointer, std::size_t pages) {
            if (m_frames == nullptr || pointer == nullptr) {
                return;
            }
            m_frames->FreePages(PointerToPage(pointer), pages);
        }

        // Trame physique correspondant à un pointeur du mappage direct.
        [[nodiscard]] static PhysicalPage PointerToPage(const void* pointer) {
            const auto address = reinterpret_cast<std::uint64_t>(pointer);
            return PhysicalPage::Containing(
                PhysicalAddress{address - arch::Memory::DIRECT_MAP_BASE});
        }

        [[nodiscard]] aura::kernel::memory::PhysicalMemoryManager& Frames() { return *m_frames; }

    private:
        aura::kernel::memory::PhysicalMemoryManager* m_frames = nullptr;
    };

    static_assert(PageSource<PhysicalPageSource>,
                  "PhysicalPageSource doit satisfaire le contrat PageSource");

}
 // namespace aura::kernel::memory