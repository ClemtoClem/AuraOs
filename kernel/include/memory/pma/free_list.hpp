#pragma once

/**
 * @brief Allocateur à liste chaînée de trames libres.
 *
 * ## Ce qu'il vaut
 * Allocation et libération en temps constant, sans recherche ni parcours : on
 * empile et on dépile. C'est l'allocateur le plus rapide qui soit — et le plus
 * limité, car une liste ne dit rien de la contiguïté. Il ne sait donc rendre que
 * des trames isolées.
 *
 * Il convient à l'amorçage, aux configurations très contraintes, et servira de
 * cache par cœur au-dessus de l'allocateur binaire (jalon 5) : là où l'on ne
 * demande jamais qu'une trame à la fois, payer une recherche n'aurait pas de sens.
 *
 * ## Où vivent les chaînages
 * Dans PageMetadata, et non dans la page libre elle-même. L'astuce habituelle
 * — ranger le pointeur suivant dans la trame qu'on vient de libérer — oblige à
 * garder toute la mémoire physique accessible en permanence. Passer par les
 * métadonnées libère le noyau de cette contrainte, au prix d'une indirection.
 */
#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/page_metadata.hpp"
#include "memory/pma/physical_allocator.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Pile de trames libres.
     *
     * Invariants : une trame présente dans la liste porte le drapeau Free ; une
     * trame distribuée ne le porte pas. La double libération est détectée.
     *
     * Garanties SMP : verrou interne masquant les interruptions.
     */
    class FreeListAllocator {
    public:
        constexpr FreeListAllocator() = default;

        FreeListAllocator(const FreeListAllocator&)            = delete;
        FreeListAllocator& operator=(const FreeListAllocator&) = delete;

        /**
         * @brief Rattache l'allocateur à une table de métadonnées.
         * 
         * La liste est vide au départ : les trames arrivent par Release().
         */
        MemoryStatus Initialise(PageMetadataTable& metadata);

        // Verse une plage entière dans la liste.
        MemoryStatus Release(PhysicalRange range);
        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePage();

        /**
         * @brief Réussit seulement pour une trame unique.
         * 
         * Une liste chaînée ne conserve aucune information de voisinage : elle
         * ne peut pas garantir la contiguïté. Renvoyer NoSpace est plus honnête
         * que de rendre des trames dispersées à un appelant qui les attend
         * consécutives — un tampon DMA, par exemple.
         */
        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePages(std::uint64_t count);
        [[nodiscard]] MemoryResult<PhysicalPage> AllocateOrder(Order order);

        void FreePage(PhysicalPage page);
        void FreePages(PhysicalPage page, std::uint64_t count);
        void FreeOrder(PhysicalPage page, Order order);

        [[nodiscard]] std::uint64_t FreePageCount() const { return m_free; }
        [[nodiscard]] std::uint64_t TotalPageCount() const { return m_total; }
        [[nodiscard]] bool IsReady() const { return m_metadata != nullptr; }

    private:
        void PushLocked(PhysicalPage page);

        PageMetadataTable* m_metadata = nullptr;
        std::uint32_t      m_head     = NO_FRAME;
        std::uint64_t      m_free     = 0;
        std::uint64_t      m_total    = 0;

        mutable IrqSpinlock m_lock;
    };

    static_assert(PhysicalAllocator<FreeListAllocator>, "FreeListAllocator doit satisfaire le contrat commun");

}
 // namespace aura::kernel::memory