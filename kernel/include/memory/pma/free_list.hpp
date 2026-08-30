#pragma once

/**
 * @brief Allocateur a liste chainee de trames libres.
 *
 * ## Ce qu'il vaut
 *
 * Allocation et liberation en temps constant, sans recherche ni parcours : on
 * empile et on depile. C'est l'allocateur le plus rapide qui soit — et le plus
 * limite, car une liste ne dit rien de la contiguite. Il ne sait donc rendre que
 * des trames isolees.
 *
 * Il convient a l'amorcage, aux configurations tres contraintes, et servira de
 * cache par coeur au-dessus de l'allocateur binaire (jalon 5) : la ou l'on ne
 * demande jamais qu'une trame a la fois, payer une recherche n'aurait pas de sens.
 *
 * ## Ou vivent les chainages
 *
 * Dans PageMetadata, et non dans la page libre elle-meme. L'astuce habituelle
 * — ranger le pointeur suivant dans la trame qu'on vient de liberer — oblige a
 * garder toute la memoire physique accessible en permanence. Passer par les
 * metadonnees libere le noyau de cette contrainte, au prix d'une indirection.
 */

#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/page_metadata.hpp"
#include "memory/pma/physical_allocator.hpp"
#include "memory/sync/spinlock.hpp"

namespace kernel::memory {

    /**
     * @brief Pile de trames libres.
     *
     * Invariants : une trame presente dans la liste porte le drapeau Free ; une
     * trame distribuee ne le porte pas. La double liberation est detectee.
     *
     * Garanties SMP : verrou interne masquant les interruptions.
     */
    class FreeListAllocator {
    public:
        constexpr FreeListAllocator() = default;

        FreeListAllocator(const FreeListAllocator&)            = delete;
        FreeListAllocator& operator=(const FreeListAllocator&) = delete;

        /**
         * @brief Rattache l'allocateur a une table de metadonnees.
         *
         * La liste est vide au depart : les trames arrivent par Release().
         */
        MemoryStatus Initialise(PageMetadataTable& metadata);

        /// Verse une plage entiere dans la liste.
        MemoryStatus Release(PhysicalRange range);

        [[nodiscard]] MemoryResult<PhysicalPage> AllocatePage();

        /**
         * @brief Reussit seulement pour une trame unique.
         *
         * Une liste chainee ne conserve aucune information de voisinage : elle
         * ne peut pas garantir la contiguite. Renvoyer NoSpace est plus honnete
         * que de rendre des trames dispersees a un appelant qui les attend
         * consecutives — un tampon DMA, par exemple.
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

    static_assert(PhysicalAllocator<FreeListAllocator>,
                  "FreeListAllocator doit satisfaire le contrat commun");

} /* namespace kernel::memory */
