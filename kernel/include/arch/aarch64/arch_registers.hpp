#pragma once

/**
 * @brief Registres système AArch64 (ARMv8-A) manipulés par la HAL.
 *
 * Contrairement au x86 où les registres de contrôle ont des instructions
 * dédiées, ARM expose tout son état système via les instructions génériques
 * `mrs` (lecture) et `msr` (écriture) sur des registres nommés.
 */

#include <cstdint>

namespace aarch64 {

    /// Lit un registre système par son nom (ex: ReadSysReg("sctlr_el1")).
    #define AARCH64_READ_SYSREG(name)                                          \
        ([]() -> std::uint64_t {                                               \
            std::uint64_t value;                                               \
            asm volatile("mrs %0, " name : "=r"(value));                       \
            return value;                                                      \
        }())

    /// Écrit un registre système, suivie d'une barrière d'instruction.
    #define AARCH64_WRITE_SYSREG(name, value)                                  \
        do {                                                                   \
            asm volatile("msr " name ", %0" : : "r"(std::uint64_t(value)));    \
            asm volatile("isb");                                               \
        } while (false)

    // ====================================================
    // SCTLR_EL1 — System Control Register
    // ====================================================

    constexpr std::uint64_t SCTLR_M   = 1ull << 0;  // MMU Enable
    constexpr std::uint64_t SCTLR_A   = 1ull << 1;  // Alignment Check
    constexpr std::uint64_t SCTLR_C   = 1ull << 2;  // Data Cache
    constexpr std::uint64_t SCTLR_SA  = 1ull << 3;  // Stack Alignment Check
    constexpr std::uint64_t SCTLR_I   = 1ull << 12; // Instruction Cache
    constexpr std::uint64_t SCTLR_WXN = 1ull << 19; // Write implies eXecute Never
    constexpr std::uint64_t SCTLR_EE  = 1ull << 25; // Exception Endianness

    /// Bits RES1 de SCTLR_EL1 : les laisser à zéro rend le comportement imprévisible.
    constexpr std::uint64_t SCTLR_EL1_RES1 = (1ull << 11) | (1ull << 20) | (1ull << 22) |
                                             (1ull << 23) | (1ull << 28) | (1ull << 29);

    // ====================================================
    // PSTATE / SPSR
    // ====================================================

    constexpr std::uint64_t PSTATE_F = 1ull << 6; // FIQ masquée
    constexpr std::uint64_t PSTATE_I = 1ull << 7; // IRQ masquée
    constexpr std::uint64_t PSTATE_A = 1ull << 8; // SError masquée
    constexpr std::uint64_t PSTATE_D = 1ull << 9; // Debug masqué

    /// PSTATE d'un fil neuf : EL1h, interruptions autorisées.
    constexpr std::uint64_t SPSR_EL1H_ENABLED = 0x5;

    // ====================================================
    // TCR_EL1 — Translation Control Register
    // ====================================================

    /// Nombre de bits d'adresse virtuelle utilisés (48 bits => T*SZ = 16).
    constexpr std::uint64_t TCR_T0SZ_SHIFT = 0;
    constexpr std::uint64_t TCR_T1SZ_SHIFT = 16;

    constexpr std::uint64_t TCR_TG0_4K  = 0ull << 14; // Granule utilisateur 4 Kio
    constexpr std::uint64_t TCR_TG1_4K  = 2ull << 30; // Granule noyau 4 Kio

    constexpr std::uint64_t TCR_IRGN0_WBWA = 1ull << 8;  // Cache interne write-back
    constexpr std::uint64_t TCR_ORGN0_WBWA = 1ull << 10; // Cache externe write-back
    constexpr std::uint64_t TCR_SH0_INNER  = 3ull << 12; // Partage interne
    constexpr std::uint64_t TCR_IRGN1_WBWA = 1ull << 24;
    constexpr std::uint64_t TCR_ORGN1_WBWA = 1ull << 26;
    constexpr std::uint64_t TCR_SH1_INNER  = 3ull << 28;

    constexpr std::uint64_t TCR_IPS_SHIFT  = 32; // Intermediate Physical Size
    constexpr std::uint64_t TCR_AS_16BIT   = 1ull << 36;

    // ====================================================
    // MAIR_EL1 — Memory Attribute Indirection Register
    // ====================================================

    // Chaque octet de MAIR décrit un type de mémoire ; les descripteurs de page
    // ne portent qu'un index de 3 bits vers l'un de ces huit octets.
    constexpr std::uint8_t MAIR_DEVICE_nGnRnE = 0x00; // MMIO strict, sans réordonnancement
    constexpr std::uint8_t MAIR_NORMAL_NC     = 0x44; // Normale, non cachable
    constexpr std::uint8_t MAIR_NORMAL_WB     = 0xFF; // Normale, write-back, allocate

    constexpr std::uint8_t MAIR_INDEX_DEVICE     = 0;
    constexpr std::uint8_t MAIR_INDEX_NORMAL_NC  = 1;
    constexpr std::uint8_t MAIR_INDEX_NORMAL_WB  = 2;

    constexpr std::uint64_t MAIR_VALUE =
        (static_cast<std::uint64_t>(MAIR_DEVICE_nGnRnE) << (8 * MAIR_INDEX_DEVICE)) |
        (static_cast<std::uint64_t>(MAIR_NORMAL_NC)     << (8 * MAIR_INDEX_NORMAL_NC)) |
        (static_cast<std::uint64_t>(MAIR_NORMAL_WB)     << (8 * MAIR_INDEX_NORMAL_WB));

    // ====================================================
    // DESCRIPTEURS DE TABLE DE TRADUCTION
    // ====================================================

    constexpr std::uint64_t DESC_VALID     = 1ull << 0;
    constexpr std::uint64_t DESC_TABLE     = 1ull << 1; // Niveaux 0..2 : pointe une table
    constexpr std::uint64_t DESC_PAGE      = 1ull << 1; // Niveau 3 : pointe une page
    constexpr std::uint64_t DESC_BLOCK     = 0ull << 1; // Niveaux 1..2 : bloc de 1 Gio / 2 Mio

    constexpr std::uint64_t DESC_ATTR_SHIFT = 2;        // Index MAIR (3 bits)
    constexpr std::uint64_t DESC_NS         = 1ull << 5;
    constexpr std::uint64_t DESC_AP_RW_EL1  = 0ull << 6;
    constexpr std::uint64_t DESC_AP_RW_ALL  = 1ull << 6; // Accessible depuis EL0
    constexpr std::uint64_t DESC_AP_RO_EL1  = 2ull << 6;
    constexpr std::uint64_t DESC_AP_RO_ALL  = 3ull << 6;
    constexpr std::uint64_t DESC_SH_INNER   = 3ull << 8;
    constexpr std::uint64_t DESC_AF         = 1ull << 10; // Access Flag : sans lui, faute d'accès
    constexpr std::uint64_t DESC_nG         = 1ull << 11; // Non global
    constexpr std::uint64_t DESC_PXN        = 1ull << 53; // Exécution interdite au noyau
    constexpr std::uint64_t DESC_UXN        = 1ull << 54; // Exécution interdite à l'utilisateur

    /// Masque des bits 12..47 : adresse physique portée par le descripteur.
    constexpr std::uint64_t DESC_ADDRESS_MASK = 0x0000'FFFF'FFFF'F000ull;

    /**
     * @brief Base des numéros de vecteur attribués aux exceptions synchrones.
     *
     * La table de gestionnaires de HAL::Interrupt est indexée par INTID du GIC ;
     * les classes d'exception ESR_EL1 (0..0x3F) partageraient donc les mêmes
     * index que les SGI et PPI. On les décale au-delà des INTID réellement
     * utilisés par la plateforme (SPI 32..63 sur la machine `virt`) : un
     * gestionnaire d'appel système s'enregistre ainsi sur
     * EXCEPTION_VECTOR_BASE + EC_SVC_A64.
     */
    constexpr std::uint32_t EXCEPTION_VECTOR_BASE = 192;

    // ====================================================
    // ESR_EL1 — Exception Syndrome Register
    // ====================================================

    /// Classe d'exception : bits 26..31 d'ESR_EL1.
    constexpr std::uint64_t EsrExceptionClass(std::uint64_t esr) {
        return (esr >> 26) & 0x3F;
    }

    constexpr std::uint64_t EC_UNKNOWN            = 0x00;
    constexpr std::uint64_t EC_SVC_A64            = 0x15; // Appel système depuis EL0
    constexpr std::uint64_t EC_INSTRUCTION_ABORT  = 0x21;
    constexpr std::uint64_t EC_PC_ALIGNMENT       = 0x22;
    constexpr std::uint64_t EC_DATA_ABORT_LOWER   = 0x24;
    constexpr std::uint64_t EC_DATA_ABORT_SAME    = 0x25;
    constexpr std::uint64_t EC_SP_ALIGNMENT       = 0x26;
    constexpr std::uint64_t EC_BRK_A64            = 0x3C;

} // namespace aarch64
