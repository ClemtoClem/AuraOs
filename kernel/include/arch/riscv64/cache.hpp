#pragma once

/**
 * @brief Entretien des caches, RISC-V 64.
 *
 * ## Le jeu de base n'a aucune instruction d'entretien
 *
 * Contrairement aux deux autres architectures, RISC-V ne definit dans son jeu de
 * base *aucun* moyen de nettoyer ou d'invalider une ligne de cache. L'extension
 * Zicbom en fournit — `cbo.clean`, `cbo.inval`, `cbo.flush` — mais elle est
 * optionnelle, et la machine `virt` de QEMU ne l'expose pas par defaut.
 *
 * En son absence, la seule position tenable est que la plateforme garantit la
 * coherence avec les peripheriques. C'est le cas de la machine `virt`, et de la
 * plupart des systemes RISC-V qui exposent du virtio. Les operations se reduisent
 * donc a des barrieres.
 *
 * Ce n'est pas une equivalence avec le x86 : le x86 *garantit* la coherence par
 * son protocole de bus, la ou RISC-V la laisse à la discretion de la plateforme.
 * Un portage vers un materiel non coherent devra fournir Zicbom ou son
 * equivalent, et ce fichier est le seul endroit a changer.
 */

#include <cstddef>
#include <cstdint>

#include "memory/core/address.hpp"

namespace riscv64 {

    struct CacheOps {
        /// Vrai sur les plateformes ciblees. Voir la note ci-dessus.
        static constexpr bool COHERENT_DMA = true;

        static constexpr std::size_t LINE_SIZE = 64;

        static void CleanRange(aura::kernel::memory::VirtualAddress, std::size_t) {
            // `fence w, w` suffit a rendre les ecritures visibles du
            // peripherique sur une plateforme coherente.
            asm volatile("fence w, w" : : : "memory");
        }

        static void InvalidateRange(aura::kernel::memory::VirtualAddress, std::size_t) {
            asm volatile("fence r, r" : : : "memory");
        }

        static void FlushRange(aura::kernel::memory::VirtualAddress, std::size_t) {
            Barrier();
        }

        static void Barrier() {
            asm volatile("fence iorw, iorw" : : : "memory");
        }

        static void SyncInstructions() {
            // Seule instruction d'entretien du jeu de base : elle synchronise le
            // cache d'instructions du hart courant apres une ecriture de code.
            asm volatile("fence.i" : : : "memory");
        }
    };

} // namespace riscv64
