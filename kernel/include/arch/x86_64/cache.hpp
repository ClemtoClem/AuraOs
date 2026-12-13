#pragma once

/**
 * @brief Entretien des caches, x86_64.
 *
 * ## Les caches x86 sont coherents avec le DMA
 *
 * Le protocole de coherence du bus fait espionner les transferts DMA par les
 * caches : un peripherique qui ecrit en memoire invalide de lui-meme les lignes
 * correspondantes, et une lecture DMA voit les ecritures encore en cache. Le
 * pilote n'a donc *rien* à faire, et c'est une difference de fond avec ARM.
 *
 * Les operations d'entretien se reduisent ici a des barrieres. Elles ne sont pas
 * pour autant inutiles : elles empechent le compilateur et le processeur de
 * reordonner les acces autour d'un transfert.
 *
 * `clflush` existe et sert dans deux cas que ce noyau ne rencontre pas encore :
 * la memoire persistante, et les plages marquees write-combining ou la coherence
 * n'est pas garantie.
 */

#include <cstddef>
#include <cstdint>

#include "memory/core/address.hpp"

namespace x86_64 {

    struct CacheOps {
        /// `true` si le materiel garantit la coherence avec les peripheriques.
        static constexpr bool COHERENT_DMA = true;

        /// Taille d'une ligne de cache. Soixante-quatre octets sur tout x86_64
        /// moderne ; sert a aligner les structures pour eviter le faux partage.
        static constexpr std::size_t LINE_SIZE = 64;

        /// Ecrit les lignes modifiees vers la memoire.
        static void CleanRange(aura::kernel::memory::VirtualAddress, std::size_t) {
            // Sans objet : les caches sont coherents. La barriere suffit a
            // garantir que les ecritures precedentes sont visibles.
            Barrier();
        }

        /// Abandonne les lignes, forcant une relecture depuis la memoire.
        static void InvalidateRange(aura::kernel::memory::VirtualAddress, std::size_t) {
            Barrier();
        }

        static void FlushRange(aura::kernel::memory::VirtualAddress, std::size_t) {
            Barrier();
        }

        /// Ordonne tous les acces memoire precedents vis-a-vis des suivants.
        static void Barrier() {
            asm volatile("mfence" : : : "memory");
        }

        /// Ordonne les ecritures d'instructions vis-a-vis de leur execution.
        static void SyncInstructions() {
            // Le x86 maintient la coherence entre caches de donnees et
            // d'instructions : un saut suffit, et le compilateur en produit un.
            asm volatile("" : : : "memory");
        }
    };

} // namespace x86_64
