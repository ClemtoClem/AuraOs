#pragma once

/**
 * @brief Allocateur à bitmap : un bit par trame physique.
 *
 * ## Ce qu'il vaut
 * C'est l'allocateur le plus économe en mémoire — un bit pour quatre kilooctets,
 * soit 0,003 % — et le plus simple à vérifier. En contrepartie, trouver n trames
 * consécutives demande de parcourir le bitmap : la recherche est linéaire là où
 * l'allocateur binaire répond en temps constant.
 *
 * Il reste le bon choix pour ce qui se compte en une poignée d'allocations —
 * l'amorçage, une petite configuration embarquée — et il sert de référence
 * indépendante pour vérifier le buddy.
 *
 * ## Convention
 * Bit à zéro : trame libre. Une réserve fraîchement mise à zéro est donc
 * entièrement libre, ce qui correspond à ce que rend l'allocateur d'amorçage. La
 * réservation est l'opération explicite, pas la libération.
 */
#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/bootstrap.hpp"
#include "memory/pma/physical_allocator.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Allocateur à bitmap sur une plage physique contiguë.
     *
     * Invariants : toute trame hors de la plage gérée est refusée et non
     * silencieusement ignorée ; le compteur de trames libres reste exact.
     *
     * Garanties SMP : toutes les opérations publiques prennent le verrou interne.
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
         *        marquées occupées.
         *
         * Le sens de la précaution est délibérément inverse de l'intuition :
         * rien n'est distribuable tant que l'appelant n'a pas explicitement
         * rendu les plages libres par Release(). Ainsi, oublier de déclarer une
         * région réservée ne peut pas conduire à distribuer l'image du noyau.
         */
        MemoryStatus Initialise(PhysicalRange range, BootstrapAllocator& source);

        // Rend une plage distribuable.
        MemoryStatus Release(PhysicalRange range);

        // Retire une plage de la circulation.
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

        // Index de bit d'une trame, sans vérification de bornes.
        [[nodiscard]] std::uint64_t IndexOf(PhysicalPage page) const {
            return page.Index() - m_first_frame;
        }

        [[nodiscard]] bool TestBit(std::uint64_t index) const;
        void SetBit(std::uint64_t index);
        void ClearBit(std::uint64_t index);

        // Cherche `count` bits nuls consécutifs ; NO_INDEX si échec.
        [[nodiscard]] std::uint64_t FindRun(std::uint64_t count, std::uint64_t alignment) const;
        static constexpr std::uint64_t NO_INDEX = ~std::uint64_t{0};

        std::uint64_t* m_words       = nullptr;
        std::uint64_t  m_word_count  = 0;
        std::uint64_t  m_first_frame = 0;
        std::uint64_t  m_count       = 0;
        std::uint64_t  m_free        = 0;

        // Indice de départ de la prochaine recherche : évite de reparcourir
        // depuis le début un bitmap dont la tête est saturée.
        std::uint64_t m_hint = 0;
        mutable IrqSpinlock m_lock;
    };

    static_assert(PhysicalAllocator<BitmapAllocator>,
                  "BitmapAllocator doit satisfaire le contrat commun");

}
 // namespace aura::kernel::memory