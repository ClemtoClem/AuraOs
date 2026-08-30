#pragma once

/**
 * @brief Allocateur a bitmap : un bit par trame physique.
 *
 * ## Ce qu'il vaut
 *
 * C'est l'allocateur le plus econome en memoire — un bit pour quatre kilooctets,
 * soit 0,003 % — et le plus simple a verifier. En contrepartie, trouver n trames
 * consecutives demande de parcourir le bitmap : la recherche est lineaire la ou
 * l'allocateur binaire repond en temps constant.
 *
 * Il reste le bon choix pour ce qui se compte en une poignee d'allocations —
 * l'amorcage, une petite configuration embarquee — et il sert de reference
 * independante pour verifier le buddy.
 *
 * ## Convention
 *
 * Bit a zero : trame libre. Une reserve fraichement mise a zero est donc
 * entierement libre, ce qui correspond a ce que rend l'allocateur d'amorcage. La
 * reservation est l'operation explicite, pas la liberation.
 */

#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/bootstrap.hpp"
#include "memory/pma/physical_allocator.hpp"
#include "memory/sync/spinlock.hpp"

namespace kernel::memory {

    /**
     * @brief Allocateur a bitmap sur une plage physique contigue.
     *
     * Invariants : toute trame hors de la plage geree est refusee et non
     * silencieusement ignoree ; le compteur de trames libres reste exact.
     *
     * Garanties SMP : toutes les operations publiques prennent le verrou interne.
     * Le verrou est un IrqSpinlock, l'allocation pouvant survenir depuis un
     * gestionnaire d'interruption.
     */
    class BitmapAllocator {
    public:
        constexpr BitmapAllocator() = default;

        BitmapAllocator(const BitmapAllocator&)            = delete;
        BitmapAllocator& operator=(const BitmapAllocator&) = delete;

        /**
         * @brief Prend en charge `range`, dont toutes les trames sont d'abord
         *        marquees occupees.
         *
         * Le sens de la precaution est deliberement inverse de l'intuition :
         * rien n'est distribuable tant que l'appelant n'a pas explicitement
         * rendu les plages libres par Release(). Ainsi, oublier de declarer une
         * region reservee ne peut pas conduire a distribuer l'image du noyau.
         */
        MemoryStatus Initialise(PhysicalRange range, BootstrapAllocator& source);

        /// Rend une plage distribuable.
        MemoryStatus Release(PhysicalRange range);

        /// Retire une plage de la circulation.
        MemoryStatus Reserve(PhysicalRange range);

        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePage();
        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePages(std::uint64_t count);
        [[nodiscard]] MemoryResult<PhysicalPage> AllocateOrder(Order order);

        void FreePage(PhysicalPage page);
        void FreePages(PhysicalPage page, std::uint64_t count);
        void FreeOrder(PhysicalPage page, Order order);

        [[nodiscard]] bool IsFree(PhysicalPage page) const;
        [[nodiscard]] bool Covers(PhysicalPage page) const;

        [[nodiscard]] std::uint64_t FreePageCount() const { return m_free; }
        [[nodiscard]] std::uint64_t TotalPageCount() const { return m_count; }
        [[nodiscard]] PhysicalRange Covered() const;
        [[nodiscard]] bool IsReady() const { return m_words != nullptr; }

    private:
        static constexpr std::uint64_t BITS_PER_WORD = 64;

        /// Index de bit d'une trame, sans verification de bornes.
        [[nodiscard]] std::uint64_t IndexOf(PhysicalPage page) const {
            return page.Index() - m_first_frame;
        }

        [[nodiscard]] bool TestBit(std::uint64_t index) const;
        void SetBit(std::uint64_t index);
        void ClearBit(std::uint64_t index);

        /// Cherche `count` bits nuls consecutifs ; NO_INDEX si echec.
        [[nodiscard]] std::uint64_t FindRun(std::uint64_t count, std::uint64_t alignment) const;

        static constexpr std::uint64_t NO_INDEX = ~std::uint64_t{0};

        std::uint64_t* m_words       = nullptr;
        std::uint64_t  m_word_count  = 0;
        std::uint64_t  m_first_frame = 0;
        std::uint64_t  m_count       = 0;
        std::uint64_t  m_free        = 0;

        /// Indice de depart de la prochaine recherche : evite de reparcourir
        /// depuis le debut un bitmap dont la tete est saturee.
        std::uint64_t m_hint = 0;

        mutable IrqSpinlock m_lock;
    };

    static_assert(PhysicalAllocator<BitmapAllocator>,
                  "BitmapAllocator doit satisfaire le contrat commun");

} /* namespace kernel::memory */
