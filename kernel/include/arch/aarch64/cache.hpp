#pragma once

/**
 * @file cache.hpp
 * @brief Entretien des caches, AArch64[cite: 64].
 *
 * ## Les caches ARM ne sont pas cohérents avec le DMA
 *
 * C'est la différence la plus coûteuse à découvrir tardivement[cite: 64]. Sur ARM, un
 * périphérique qui écrit en mémoire ne prévient pas les caches : le processeur
 * continuera de lire l'ancienne valeur jusqu'à ce qu'on invalide explicitement[cite: 64].
 * Symétriquement, un tampon préparé par le processeur peut n'exister que dans
 * son cache, et le périphérique lira de la mémoire périmée[cite: 64].
 *
 * D'où la discipline, invariable :
 *
 *   avant une lecture par le périphérique  -> nettoyer (Clean)
 *   après une écriture par le périphérique -> invalider (Invalidate)
 *
 * ## Granularité
 *
 * Les instructions opèrent par ligne de cache, dont la taille est annoncée par
 * CTR_EL0 et varie d'une implémentation à l'autre[cite: 64]. La supposer à 64 octets
 * laisserait des lignes non traitées sur un cœur qui en utilise 128[cite: 64].
 */

#include <cstddef>
#include <cstdint>

#include "arch/aarch64/arch_registers.hpp"
#include "memory/core/address.hpp"

namespace aarch64 {

    struct CacheOps {
        static constexpr bool COHERENT_DMA = false;

        /// Taille supposée pour l'alignement des structures[cite: 64]. La taille réelle,
        /// employée par les opérations, est lue dans CTR_EL0[cite: 64].
        static constexpr std::size_t LINE_SIZE = 64;

        /// Taille réelle d'une ligne du cache de données, en octets[cite: 64].
        static std::size_t DataLineSize() {
            // CTR_EL0.DminLine, bits 16 à 19 : logarithme du nombre de mots de
            // quatre octets que contient la plus petite ligne[cite: 64].
            const std::uint64_t control = AARCH64_READ_SYSREG("ctr_el0");
            const std::uint64_t words   = (control >> 16) & 0xF;
            return std::size_t{4} << words;
        }

        /// Écrit les lignes modifiées vers la mémoire, sans les abandonner[cite: 64].
        static void CleanRange(kernel::memory::VirtualAddress address, std::size_t size) {
            ForEachLine(address, size,
                        [](std::uint64_t line) { asm volatile("dc cvac, %0" : : "r"(line) : "memory"); });
            asm volatile("dsb sy" : : : "memory");
        }

        /**
         * @brief Abandonne les lignes sans les écrire[cite: 64].
         *
         * À n'employer qu'après un transfert du périphérique vers la mémoire :
         * toute donnée modifiée et non encore écrite serait perdue[cite: 64].
         */
        static void InvalidateRange(kernel::memory::VirtualAddress address,
                                    std::size_t size) {
            ForEachLine(address, size,
                        [](std::uint64_t line) { asm volatile("dc ivac, %0" : : "r"(line) : "memory"); });
            asm volatile("dsb sy" : : : "memory");
        }

        /// Écrit puis abandonne : sûr pour les deux sens de transfert[cite: 64].
        static void FlushRange(kernel::memory::VirtualAddress address, std::size_t size) {
            ForEachLine(address, size,
                        [](std::uint64_t line) { asm volatile("dc civac, %0" : : "r"(line) : "memory"); });
            asm volatile("dsb sy" : : : "memory");
        }

        static void Barrier() {
            asm volatile("dsb sy" : : : "memory");
            asm volatile("isb");
        }

        /// À appeler après avoir écrit du code : les deux caches sont séparés[cite: 64].
        static void SyncInstructions() {
            asm volatile(
                "dsb ish \n"
                "ic iallu \n"
                "dsb ish \n"
                "isb     \n"
                : : : "memory");
        }

    private:
        /// Applique `operation` à chaque ligne couvrant la plage[cite: 64].
        template <typename Operation>
        static void ForEachLine(kernel::memory::VirtualAddress address, std::size_t size,
                                Operation operation) {
            if (size == 0) {
                return;
            }

            const std::size_t line = DataLineSize();

            // L'alignement vers le bas est indispensable : une plage qui commence
            // au milieu d'une ligne laisserait sa première ligne non traitée[cite: 64].
            std::uint64_t       cursor = address.Value() & ~(line - 1);
            const std::uint64_t end    = address.Value() + size;

            while (cursor < end) {
                operation(cursor);
                cursor += line;
            }
        }
    };

} // namespace aarch64