#pragma once

/**
 * @brief Entretien des caches, AArch64.
 *
 * ## Les caches ARM ne sont pas coherents avec le DMA
 *
 * C'est la difference la plus couteuse a decouvrir tardivement. Sur ARM, un
 * peripherique qui ecrit en memoire ne previent pas les caches : le processeur
 * continuera de lire l'ancienne valeur jusqu'a ce qu'on invalide explicitement.
 * Symetriquement, un tampon prepare par le processeur peut n'exister que dans
 * son cache, et le peripherique lira de la memoire perimee.
 *
 * D'ou la discipline, invariable :
 *
 *   avant une lecture par le peripherique  -> nettoyer (Clean)
 *   apres une ecriture par le peripherique -> invalider (Invalidate)
 *
 * ## Granularite
 *
 * Les instructions operent par ligne de cache, dont la taille est annoncee par
 * CTR_EL0 et varie d'une implementation a l'autre. La supposer a 64 octets
 * laisserait des lignes non traitees sur un coeur qui en utilise 128.
 */

#include <cstddef>
#include <cstdint>

#include "arch/aarch64/arch_registers.hpp"
#include "memory/core/address.hpp"

namespace aarch64 {

    struct CacheOps {
        static constexpr bool COHERENT_DMA = false;

        /// Taille supposee pour l'alignement des structures. La taille reelle,
        /// employee par les operations, est lue dans CTR_EL0.
        static constexpr std::size_t LINE_SIZE = 64;

        /// Taille reelle d'une ligne du cache de donnees, en octets.
        static std::size_t DataLineSize() {
            // CTR_EL0.DminLine, bits 16 a 19 : logarithme du nombre de mots de
            // quatre octets que contient la plus petite ligne.
            const std::uint64_t control = AARCH64_READ_SYSREG("ctr_el0");
            const std::uint64_t words   = (control >> 16) & 0xF;
            return std::size_t{4} << words;
        }

        /// Ecrit les lignes modifiees vers la memoire, sans les abandonner.
        static void CleanRange(kernel::memory::VirtualAddress address, std::size_t size) {
            ForEachLine(address, size,
                        [](std::uint64_t line) { asm volatile("dc cvac, %0" : : "r"(line) : "memory"); });
            asm volatile("dsb sy" : : : "memory");
        }

        /**
         * @brief Abandonne les lignes sans les ecrire.
         *
         * A n'employer qu'apres un transfert du peripherique vers la memoire :
         * toute donnee modifiee et non encore ecrite serait perdue.
         */
        static void InvalidateRange(kernel::memory::VirtualAddress address,
                                    std::size_t size) {
            ForEachLine(address, size,
                        [](std::uint64_t line) { asm volatile("dc ivac, %0" : : "r"(line) : "memory"); });
            asm volatile("dsb sy" : : : "memory");
        }

        /// Ecrit puis abandonne : sur pour les deux sens de transfert.
        static void FlushRange(kernel::memory::VirtualAddress address, std::size_t size) {
            ForEachLine(address, size,
                        [](std::uint64_t line) { asm volatile("dc civac, %0" : : "r"(line) : "memory"); });
            asm volatile("dsb sy" : : : "memory");
        }

        static void Barrier() {
            asm volatile("dsb sy" : : : "memory");
            asm volatile("isb");
        }

        /// A appeler apres avoir ecrit du code : les deux caches sont separes.
        static void SyncInstructions() {
            asm volatile(
                "dsb ish \n"
                "ic iallu \n"
                "dsb ish \n"
                "isb     \n"
                : : : "memory");
        }

    private:
        /// Applique `operation` a chaque ligne couvrant la plage.
        template <typename Operation>
        static void ForEachLine(kernel::memory::VirtualAddress address, std::size_t size,
                                Operation operation) {
            if (size == 0) {
                return;
            }

            const std::size_t line = DataLineSize();

            // L'alignement vers le bas est indispensable : une plage qui commence
            // au milieu d'une ligne laisserait sa premiere ligne non traitee.
            std::uint64_t       cursor = address.Value() & ~(line - 1);
            const std::uint64_t end    = address.Value() + size;

            while (cursor < end) {
                operation(cursor);
                cursor += line;
            }
        }
    };

} // namespace aarch64
