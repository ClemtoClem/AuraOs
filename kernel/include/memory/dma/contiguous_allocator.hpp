#pragma once

/**
 * @brief Allocateur de mémoire physiquement contiguë.
 *
 * ## À quoi sert la contiguïté
 * Un contrôleur sans IOMMU parcourt la mémoire linéairement : lui remettre un
 * tampon dispersé revient à lui faire écrire dans ce qui suit la première page.
 * Les tables de traduction, les grandes pages et certains tampons vidéo ont le
 * même besoin.
 *
 * ## Ce que l'allocateur binaire donne déjà
 * Tout bloc d'ordre n est contigu et aligné sur sa taille. Cette couche s'y
 * appuie et n'ajoute que ce qui lui manque : la traduction des contraintes en
 * ordre, et la mémoire de ce qui a été alloué pour pouvoir le rendre.
 *
 * ## Sa limite
 * L'allocateur binaire plafonne à l'ordre 10, soit quatre mégaoctets. Au-delà,
 * la demande échoue — et c'est préférable à une recherche qui parcourrait toute
 * la mémoire pour échouer plus lentement. Servir davantage suppose une réserve
 * dédiée, mise de côté au démarrage avant toute fragmentation ; elle n'a pas
 * lieu d'être tant qu'aucun périphérique ne la réclame.
 */

#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/buddy.hpp"
#include "memory/pma/zone.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Plage physiquement contiguë, avec ce qu'il faut pour la rendre.
     */
    struct ContiguousRegion {
        PhysicalAddress physical{};
        std::uint64_t   pages = 0;

        [[nodiscard]] bool IsValid() const { return pages != 0; }
        [[nodiscard]] std::uint64_t Bytes() const { return pages * Page::SIZE; }

        [[nodiscard]] PhysicalRange Range() const {
            return PhysicalRange::FromLength(physical, Bytes());
        }
    };

    class ContiguousAllocator {
    public:
        // Plus grande allocation servie, en trames.
        static constexpr std::uint64_t MAX_PAGES = PagesInOrder(BuddyAllocator::MAX_ORDER);
        constexpr ContiguousAllocator() = default;

        explicit ContiguousAllocator(PhysicalMemoryManager& frames) : m_frames(&frames) {}

        void Bind(PhysicalMemoryManager& frames) { m_frames = &frames; }
        [[nodiscard]] bool IsReady() const { return m_frames != nullptr; }

        /**
         * @brief Alloue `pages` trames consécutives.
         * 
         * @param constraints Zone, alignement et adresse maximale. L'allocateur
         *                    binaire garantit déjà un alignement égal à la taille
         *                    du bloc ; une exigence supérieure fait servir un
         *                    bloc plus grand.
         */
        [[nodiscard]] MemoryResult<ContiguousRegion> Allocate(
            std::uint64_t pages, const PhysicalAllocationConstraints& constraints = {}) {
            if (m_frames == nullptr) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (pages == 0) {
                return lib::Err(MemoryError::InvalidRange);
            }
            if (pages > MAX_PAGES) {
                // Voir la note de l'en-tête : au-delà, il faut une réserve dédiée.
                return lib::Err(MemoryError::UnsupportedPageSize);
            }

            const auto frame = m_frames->AllocatePages(pages, constraints);
            if (frame.IsError()) {
                return lib::Err(frame.Error());
            }

            // L'allocateur binaire a pu servir un bloc plus grand que demandé,
            // pour honorer l'alignement. La région décrit ce qui a été demandé ;
            // la libération retrouvera la taille réelle dans les métadonnées.
            ++m_live;
            return lib::Ok(ContiguousRegion{frame.Value().Address(), pages});
        }

        void Free(const ContiguousRegion& region) {
            if (m_frames == nullptr || !region.IsValid()) {
                return;
            }
            m_frames->FreeOrder(PhysicalPage::Containing(region.physical), 0);
            --m_live;
        }

        [[nodiscard]] std::uint64_t LiveRegions() const { return m_live; }

    private:
        PhysicalMemoryManager* m_frames = nullptr;
        std::uint64_t
          m_live   = 0;
    };

}
 // namespace aura::kernel::memory