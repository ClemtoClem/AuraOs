#pragma once

/**
 * @brief Contrat des allocateurs de memoire physique.
 *
 * Exprime en Concept plutot qu'en classe de base virtuelle : les couches
 * superieures sont parametrees par leur allocateur, la resolution se fait a la
 * compilation, et il ne reste aucun appel indirect sur le chemin d'allocation —
 * qui est l'un des plus frequents du noyau.
 *
 * Remplacer un allocateur par un autre — bitmap pour le bootstrap, buddy pour la
 * production, allocateur par noeud NUMA plus tard — ne demande alors qu'un
 * changement de parametre de type.
 */

#include <concepts>
#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"

namespace kernel::memory {

    /**
     * @brief Ordre d'un bloc : il couvre 2^ordre trames consecutives.
     *
     * Raisonner en ordres plutot qu'en nombres de trames n'est pas un detail :
     * c'est ce qui permet a l'allocateur binaire de retrouver le voisin d'un
     * bloc par un simple OU exclusif, et donc de fusionner en temps constant.
     */
    using Order = unsigned;

    /**
     * @brief Ce que toute source de trames physiques doit savoir faire.
     *
     * Les allocations rendent la premiere trame du bloc ; la liberation exige de
     * rendre exactement ce qui a ete alloue, taille comprise. C'est volontaire :
     * retrouver la taille couterait soit une recherche, soit un en-tete par
     * bloc, alors que l'appelant la connait toujours.
     */
    template <typename T>
    concept PhysicalAllocator = requires(T& allocator, const T& constant,
                                         PhysicalPage page, std::uint64_t count,
                                         Order order) {
        // Une trame unique. Chemin le plus frequent, donc le plus optimise.
        { allocator.AllocatePage() } -> std::same_as<MemoryResult<PhysicalPage>>;
        { allocator.FreePage(page) } -> std::same_as<void>;

        // Plusieurs trames physiquement consecutives.
        { allocator.AllocatePages(count) } -> std::same_as<MemoryResult<PhysicalPage>>;
        { allocator.FreePages(page, count) } -> std::same_as<void>;

        // Bloc de 2^ordre trames, aligne sur sa propre taille.
        { allocator.AllocateOrder(order) } -> std::same_as<MemoryResult<PhysicalPage>>;
        { allocator.FreeOrder(page, order) } -> std::same_as<void>;

        // Etat, pour le diagnostic et les tests.
        { constant.FreePageCount() } -> std::same_as<std::uint64_t>;
        { constant.TotalPageCount() } -> std::same_as<std::uint64_t>;
    };

    /// Nombre de trames couvertes par un bloc d'ordre `order`.
    [[nodiscard]] constexpr std::uint64_t PagesInOrder(Order order) {
        return std::uint64_t{1} << order;
    }

    /// Plus petit ordre couvrant `count` trames.
    [[nodiscard]] constexpr Order OrderFor(std::uint64_t count) {
        Order order = 0;
        while (PagesInOrder(order) < count) {
            ++order;
        }
        return order;
    }

} /* namespace kernel::memory */
