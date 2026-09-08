#pragma once

/**
 * @file msr.hpp
 * @brief Registres spécifiques au modèle (*Model-Specific Registers*).
 *
 * ## Ce qu'ils sont
 *
 * Un espace de registres 64 bits adressé par numéro, à part des registres
 * généraux et des registres de contrôle. C'est là que vit tout ce que le x86 a
 * ajouté depuis le 386 sans place ailleurs : base des segments FS et GS en mode
 * long, activation du mode 64 bits, base de l'APIC, compteurs de performance,
 * attributs de cache.
 *
 * ## Pourquoi un module
 *
 * Le noyau en lisait déjà — la base per-CPU — avec un bloc d'assembleur écrit à
 * la main et un numéro de registre en constante locale. Trois choses s'y
 * perdaient : le numéro n'était nommé qu'à un endroit, la recomposition des deux
 * moitiés de 32 bits était réécrite à chaque usage, et rien ne disait qu'une
 * lecture de MSR sur un processeur qui n'en a pas lève une exception.
 *
 * ## L'accès n'est pas gratuit ni toujours permis
 *
 * `RDMSR` et `WRMSR` sont sérialisantes et coûtent des dizaines de cycles :
 * elles n'ont rien à faire sur un chemin chaud. Et elles n'existent que si
 * `CPUID` annonce `CpuFeature::Msr` — vrai sur tout x86_64, mais le vérifier
 * reste le seul moyen de ne pas fauter sur un matériel inattendu.
 */

#include <cstdint>

#include "arch/x86_64/arch_registers.hpp"

namespace x86_64 {

    /// Numéros des registres dont le noyau se sert.
    enum class MsrNumber : std::uint32_t {
        ApicBase      = 0x0000'001B, ///< Base physique et activation de l'APIC local
        Efer          = 0xC000'0080, ///< Extended Feature Enable : mode long, NX
        FsBase        = 0xC000'0100, ///< Base du segment FS
        GsBase        = 0xC000'0101, ///< Base du segment GS — l'état par cœur du noyau
        KernelGsBase  = 0xC000'0102, ///< Base de GS à échanger par `swapgs`
        TscDeadline   = 0x0000'06E0, ///< Échéance absolue de la minuterie de l'APIC
        MtrrDefType   = 0x0000'02FF, ///< Type de cache par défaut hors plages MTRR
    };

    // Les bits d'IA32_EFER (`EFER_SCE`, `EFER_LME`, `EFER_LMA`, `EFER_NXE`) sont
    // déclarés par `arch_registers.hpp`, où ils vivaient avant que ce module
    // n'existe. Les redéclarer ici en ferait deux sources de vérité pour la même
    // poignée de bits.

    // --- Bits d'IA32_APIC_BASE ---
    /// L'APIC local est en service au niveau **matériel**, avant tout réglage logiciel.
    inline constexpr std::uint64_t APIC_BASE_ENABLE = 1ull << 11;
    /// Mode x2APIC : les registres passent des projections mémoire aux MSR.
    inline constexpr std::uint64_t APIC_BASE_X2APIC = 1ull << 10;
    /// Ce cœur est celui d'amorçage.
    inline constexpr std::uint64_t APIC_BASE_BSP    = 1ull << 8;

    class Msr {
    public:
        /**
         * @brief Lit un registre spécifique au modèle.
         *
         * @pre `CPUID` annonce `CpuFeature::Msr`, et le numéro existe sur ce
         *      processeur. Un numéro inconnu lève `#GP`, que le noyau traite en
         *      panique — c'est voulu : lire un registre inexistant est un bogue,
         *      pas une condition à gérer.
         */
        [[nodiscard]] static std::uint64_t Read(MsrNumber number) {
            std::uint32_t low  = 0;
            std::uint32_t high = 0;

            // Le résultat arrive en deux moitiés, EDX portant les poids forts.
            asm volatile("rdmsr"
                         : "=a"(low), "=d"(high)
                         : "c"(static_cast<std::uint32_t>(number)));

            return (static_cast<std::uint64_t>(high) << 32) | low;
        }

        /// @copydoc Read
        static void Write(MsrNumber number, std::uint64_t value) {
            asm volatile("wrmsr"
                         :
                         : "c"(static_cast<std::uint32_t>(number)),
                           "a"(static_cast<std::uint32_t>(value)),
                           "d"(static_cast<std::uint32_t>(value >> 32))
                         : "memory");
        }

        /// Pose des bits sans toucher aux autres.
        static void SetBits(MsrNumber number, std::uint64_t bits) {
            Write(number, Read(number) | bits);
        }

        /// Efface des bits sans toucher aux autres.
        static void ClearBits(MsrNumber number, std::uint64_t bits) {
            Write(number, Read(number) & ~bits);
        }
    };

} /* namespace x86_64 */
