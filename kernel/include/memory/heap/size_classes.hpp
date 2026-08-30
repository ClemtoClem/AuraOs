#pragma once

/**
 * @brief Classes de tailles du tas.
 *
 * ## Pourquoi des classes
 *
 * Servir chaque demande a l'octet pres imposerait de suivre la taille de chaque
 * bloc et de recoller les voisins libres — un allocateur a liste de blocs, dont
 * la fragmentation externe finit toujours par gagner. Regrouper les demandes en
 * quelques dizaines de tailles fixes supprime le probleme : deux blocs d'une
 * meme classe sont interchangeables, et la liberation redevient un empilage.
 *
 * Le prix est la perte interne : 100 octets demandes en consomment 112.
 *
 * ## Choix des paliers
 *
 * Des puissances de deux seules gaspilleraient jusqu'a la moitie de chaque bloc.
 * Un palier intermediaire ramene la perte maximale a un tiers, pour seulement
 * quelques classes de plus. Sous 128 octets, ou se concentrent la plupart des
 * objets d'un noyau, les paliers sont resserres a 16 octets.
 */

#include <bit>
#include <cstddef>
#include <cstdint>

namespace kernel::memory {

    /**
     * @brief Tailles servies par le tas, en octets, par ordre croissant.
     *
     * Au-dela de la derniere, la demande court-circuite le tas et va droit au
     * gestionnaire de pages : allouer trois kilooctets dans un slab d'une page
     * n'aurait plus aucun interet.
     */
    inline constexpr std::size_t SIZE_CLASSES[] = {
        8,   16,  32,  48,  64,  80,   96,   112,
        128, 192, 256, 384, 512, 768,  1024, 1536,
        2048,
    };

    inline constexpr std::size_t SIZE_CLASS_COUNT =
        sizeof(SIZE_CLASSES) / sizeof(SIZE_CLASSES[0]);

    /// Plus grande demande servie par un slab.
    inline constexpr std::size_t LARGEST_SIZE_CLASS = SIZE_CLASSES[SIZE_CLASS_COUNT - 1];

    /// Alignement minimal garanti par le tas, quelle que soit la taille.
    ///
    /// Seize octets couvrent tous les types fondamentaux des trois
    /// architectures, y compris les types 128 bits que le compilateur peut
    /// employer pour copier des structures.
    inline constexpr std::size_t MINIMUM_ALIGNMENT = 16;

    /**
     * @brief Indice de la classe servant `size` octets.
     * @returns SIZE_CLASS_COUNT si la demande depasse la derniere classe.
     */
    [[nodiscard]] constexpr std::size_t SizeClassOf(std::size_t size) {
        if (size == 0 || size > LARGEST_SIZE_CLASS) {
            return SIZE_CLASS_COUNT;
        }
        for (std::size_t index = 0; index < SIZE_CLASS_COUNT; ++index) {
            if (size <= SIZE_CLASSES[index]) {
                return index;
            }
        }
        return SIZE_CLASS_COUNT;
    }

    [[nodiscard]] constexpr std::size_t SizeClassBytes(std::size_t index) {
        return (index < SIZE_CLASS_COUNT) ? SIZE_CLASSES[index] : 0;
    }

    /// `true` si la demande doit court-circuiter les slabs.
    [[nodiscard]] constexpr bool IsLargeRequest(std::size_t size, std::size_t alignment) {
        return size > LARGEST_SIZE_CLASS || alignment > MINIMUM_ALIGNMENT;
    }

    // Les classes doivent rester triees et alignees : le reste du tas en depend.
    static_assert(SIZE_CLASSES[0] >= sizeof(void*),
                  "La plus petite classe doit pouvoir contenir un chainage");

} /* namespace kernel::memory */
