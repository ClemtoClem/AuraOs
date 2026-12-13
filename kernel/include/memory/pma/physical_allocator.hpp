#pragma once

/**
 * @brief Contrat des allocateurs de mémoire physique.
 *
 * Exprimé en Concept plutôt qu'en classe de base virtuelle : les couches
 * supérieures sont paramétrées par leur allocateur, la résolution se fait à la
 * compilation, et il ne reste aucun appel indirect sur le chemin d'allocation —
 * qui est l'un des plus fréquents du noyau.
 *
 * Remplacer un allocateur par un autre — bitmap pour le bootstrap, buddy pour la
 * production, allocateur par nœud NUMA plus tard — ne demande alors qu'un
 * changement de paramètre de type.
 */
#include <concepts>
#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Ordre d'un bloc : il couvre 2^ordre trames consécutives.
     *
     * Raisonner en ordres plutôt qu'en nombres de trames n'est pas un détail :
     * c'est ce qui permet à l'allocateur binaire de retrouver le voisin d'un
     * bloc par un simple OU exclusif, et donc de fusionner en temps constant.
     */
    using Order = unsigned;

    /**
     * @brief Ce que toute source de trames physiques doit savoir faire.
     *
     * Les allocations rendent la première trame du bloc ; la libération exige de
     * rendre exactement ce qui a été alloué, taille comprise. C'est volontaire :
     * retrouver la taille coûterait soit une recherche, soit un en-tête par
     * bloc, alors que l'appelant la connaît toujours.
     */
    template <typename T>
    concept PhysicalAllocator = requires(T& allocator, const T& constant,
                                         PhysicalPage page, std::uint64_t count,
                                         Order order) {
        // Une trame unique. Chemin le plus fréquent, donc le plus optimisé.
        { allocator.AllocatePage() } -> std::same_as<MemoryResult<PhysicalPage>>;
        { allocator.FreePage(page) } -> std::same_as<void>;

        // Plusieurs trames physiquement consécutives.
        { allocator.AllocatePages(count) } -> std::same_as<MemoryResult<PhysicalPage>>;
        { allocator.FreePages(page, count) } -> std::same_as<void>;

        // Bloc de 2^ordre trames, aligné sur sa propre taille.
        { allocator.AllocateOrder(order) } -> std::same_as<MemoryResult<PhysicalPage>>;
        { allocator.FreeOrder(page, order) } -> std::same_as<void>;

        // État, pour le diagnostic et les tests.
        { constant.FreePageCount() } -> std::same_as<std::uint64_t>;
        { constant.TotalPageCount() } -> std::same_as<std::uint64_t>;
    };

    // Nombre de trames couvertes par un bloc d'ordre `order`.
    [[nodiscard]] constexpr std::uint64_t PagesInOrder(Order order) {
        return std::uint64_t{1} << order;
    }

    // Plus petit ordre couvrant `count` trames.
    [[nodiscard]] constexpr Order OrderFor(std::uint64_t count) {
        Order order = 0;
        while (PagesInOrder(order) < count) {
            ++order;
        }
        return order;
    }

}
 // namespace aura::kernel::memory