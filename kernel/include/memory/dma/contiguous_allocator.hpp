#pragma once

/**
 * @brief Allocateur de memoire physiquement contigue.
 *
 * ## A quoi sert la contiguite
 *
 * Un controleur sans IOMMU parcourt la memoire lineairement : lui remettre un
 * tampon disperse revient a lui faire ecrire dans ce qui suit la premiere page.
 * Les tables de traduction, les grandes pages et certains tampons video ont le
 * meme besoin.
 *
 * ## Ce que l'allocateur binaire donne deja
 *
 * Tout bloc d'ordre n est contigu *et* aligne sur sa taille. Cette couche s'y
 * appuie et n'ajoute que ce qui lui manque : la traduction des contraintes en
 * ordre, et la memoire de ce qui a ete alloue pour pouvoir le rendre.
 *
 * ## Sa limite
 *
 * L'allocateur binaire plafonne a l'ordre 10, soit quatre megaoctets. Au-dela,
 * la demande echoue — et c'est preferable à une recherche qui parcourrait toute
 * la memoire pour echouer plus lentement. Servir davantage suppose une reserve
 * dediee, mise de cote au demarrage avant toute fragmentation ; elle n'a pas
 * lieu d'etre tant qu'aucun peripherique ne la reclame.
 */

#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/buddy.hpp"
#include "memory/pma/zone.hpp"

namespace kernel::memory {

    /**
     * @brief Plage physiquement contigue, avec ce qu'il faut pour la rendre.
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
        /// Plus grande allocation servie, en trames.
        static constexpr std::uint64_t MAX_PAGES = PagesInOrder(BuddyAllocator::MAX_ORDER);

        constexpr ContiguousAllocator() = default;

        explicit ContiguousAllocator(PhysicalMemoryManager& frames) : m_frames(&frames) {}

        void Bind(PhysicalMemoryManager& frames) { m_frames = &frames; }
        [[nodiscard]] bool IsReady() const { return m_frames != nullptr; }

        /**
         * @brief Alloue `pages` trames consecutives.
         *
         * @param constraints Zone, alignement et adresse maximale. L'allocateur
         *                    binaire garantit deja un alignement egal à la taille
         *                    du bloc ; une exigence superieure fait servir un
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
                // Voir la note de l'en-tete : au-dela, il faut une reserve dediee.
                return lib::Err(MemoryError::UnsupportedPageSize);
            }

            const auto frame = m_frames->AllocatePages(pages, constraints);
            if (frame.IsError()) {
                return lib::Err(frame.Error());
            }

            // L'allocateur binaire a pu servir un bloc plus grand que demande,
            // pour honorer l'alignement. La region decrit ce qui a ete *demande* ;
            // la liberation retrouvera la taille reelle dans les metadonnees.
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
        std::uint64_t          m_live   = 0;
    };

} /* namespace kernel::memory */
