#pragma once

/**
 * @brief Allocateur binaire (buddy).
 *
 * ## L'idee
 *
 * Toute la memoire est vue comme des blocs de 2^n trames, alignes sur leur
 * propre taille. Un bloc trop grand se coupe en deux moities — deux *compagnons*
 * — et deux compagnons libres se recollent.
 *
 * L'alignement sur la taille rend le compagnon d'un bloc calculable en une
 * instruction :
 *
 * @code
 * compagnon = trame ^ (1 << ordre)
 * @endcode
 *
 * C'est ce qui distingue cet allocateur d'une simple liste : allocation,
 * liberation *et fusion* sont en temps constant, alors qu'une recherche de
 * plage contigue dans un bitmap est lineaire.
 *
 * ## Ce qu'il coute
 *
 * De la fragmentation interne : demander 5 trames en consomme 8. C'est le prix
 * de la contiguite garantie, dont ont besoin les tables de traduction, les
 * tampons DMA et les grandes pages.
 *
 * ## Numerotation absolue
 *
 * Les compagnons se calculent sur les numeros de trame *absolus*, et non
 * relatifs au debut de la plage geree. C'est ce qui garantit qu'un bloc d'ordre
 * n est réellement aligne sur 2^n trames dans l'espace physique — ce qu'exige un
 * controleur DMA. Une numerotation relative n'obligerait a aligner que la plage,
 * gaspillant jusqu'a quatre megaoctets a son debut.
 */

#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/page_metadata.hpp"
#include "memory/pma/physical_allocator.hpp"
#include "memory/sync/spinlock.hpp"

namespace kernel::memory {

    class BuddyAllocator {
    public:
        /**
         * @brief Plus grand ordre gère : blocs de 2^10 trames, soit 4 Mio.
         *
         * La meme borne que Linux. Au-dela, la fragmentation interne devient
         * prohibitive et les rares besoins — un tampon DMA geant — passent par
         * l'allocateur contigu dedie du jalon 5.
         */
        static constexpr Order MAX_ORDER = 10;
        static constexpr std::uint64_t ORDER_COUNT = MAX_ORDER + 1;

        constexpr BuddyAllocator() = default;

        BuddyAllocator(const BuddyAllocator&)            = delete;
        BuddyAllocator& operator=(const BuddyAllocator&) = delete;

        /**
         * @brief Rattache l'allocateur a une table de metadonnees.
         * @post Aucune trame n'est distribuable avant un Release().
         */
        MemoryStatus Initialise(PageMetadataTable& metadata);

        /**
         * @brief Verse une plage dans l'allocateur.
         *
         * La plage est decoupee en blocs alignes du plus grand ordre possible :
         * une plage de 100 trames commencant a une frontiere de 4 trames donnera
         * un bloc d'ordre 2, un d'ordre 5, un d'ordre 6, et ainsi de suite.
         */
        MemoryStatus Release(PhysicalRange range);

        [[nodiscard]] MemoryResult<PhysicalPage> AllocateOrder(Order order);
        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePage();

        /**
         * @brief Alloue au moins `count` trames consecutives.
         *
         * Arrondit a l'ordre superieur : demander 5 trames en consomme 8. La
         * liberation doit rendre le meme nombre, jamais la puissance de deux.
         */
        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePages(std::uint64_t count);

        void FreeOrder(PhysicalPage page, Order order);
        void FreePage(PhysicalPage page);
        void FreePages(PhysicalPage page, std::uint64_t count);

        [[nodiscard]] std::uint64_t FreePageCount() const { return m_free; }
        [[nodiscard]] std::uint64_t TotalPageCount() const { return m_total; }
        [[nodiscard]] bool IsReady() const { return m_metadata != nullptr; }

        /// Nombre de blocs libres d'un ordre donne. Sert au diagnostic de
        /// fragmentation et aux tests.
        [[nodiscard]] std::uint64_t FreeBlockCount(Order order) const;

        /// Plus grand ordre encore disponible ; MAX_ORDER + 1 si tout est pris.
        [[nodiscard]] Order LargestFreeOrder() const;

    private:
        // Toutes ces methodes supposent le verrou deja pris.
        void  PushLocked(PhysicalPage page, Order order);
        void  RemoveLocked(PhysicalPage page, Order order);
        [[nodiscard]] PhysicalPage PopLocked(Order order);
        [[nodiscard]] bool IsBuddyMergeable(PhysicalPage buddy, Order order) const;

        PageMetadataTable* m_metadata = nullptr;

        /// Tete de liste par ordre, en numero de trame.
        std::uint32_t m_heads[ORDER_COUNT] = {};
        std::uint64_t m_blocks[ORDER_COUNT] = {};

        std::uint64_t m_free  = 0;
        std::uint64_t m_total = 0;

        mutable IrqSpinlock m_lock;
    };

    static_assert(PhysicalAllocator<BuddyAllocator>,
                  "BuddyAllocator doit satisfaire le contrat commun");

} /* namespace kernel::memory */
