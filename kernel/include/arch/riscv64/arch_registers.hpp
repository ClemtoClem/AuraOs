#pragma once

/**
 * @brief Registres de controle et de statut (CSR) du RISC-V 64 bits.
 *
 * RISC-V definit trois modes de privilege : M (machine, le plus haut), S
 * (superviseur) et U (utilisateur). Le noyau s'execute en mode S, au-dessus
 * d'un firmware M qui implemente la SBI (voir sbi.hpp) : c'est l'equivalent du
 * couple EL2/EL1 sur ARM. Tous les CSR manipules ici sont donc les variantes
 * « s » (sstatus, sie, stvec...), les variantes « m » etant hors de portee.
 */

#include <cstdint>

namespace riscv64 {

    /// Lit un CSR par son nom (ex: ReadCsr("sstatus")).
    #define RISCV_READ_CSR(name)                                               \
        ([]() -> std::uint64_t {                                               \
            std::uint64_t value;                                               \
            asm volatile("csrr %0, " name : "=r"(value));                      \
            return value;                                                      \
        }())

    #define RISCV_WRITE_CSR(name, value)                                       \
        do {                                                                   \
            asm volatile("csrw " name ", %0"                                   \
                         : : "rK"(std::uint64_t(value)) : "memory");           \
        } while (false)

    /// Positionne les bits de `mask` dans le CSR, et renvoie sa valeur precedente.
    #define RISCV_SET_CSR(name, mask)                                          \
        ([](std::uint64_t bits) -> std::uint64_t {                             \
            std::uint64_t previous;                                            \
            asm volatile("csrrs %0, " name ", %1"                              \
                         : "=r"(previous) : "rK"(bits) : "memory");            \
            return previous;                                                   \
        }(std::uint64_t(mask)))

    /// Efface les bits de `mask` dans le CSR, et renvoie sa valeur precedente.
    #define RISCV_CLEAR_CSR(name, mask)                                        \
        ([](std::uint64_t bits) -> std::uint64_t {                             \
            std::uint64_t previous;                                            \
            asm volatile("csrrc %0, " name ", %1"                              \
                         : "=r"(previous) : "rK"(bits) : "memory");            \
            return previous;                                                   \
        }(std::uint64_t(mask)))

    // ====================================================
    // SSTATUS — etat du mode superviseur
    // ====================================================

    constexpr std::uint64_t SSTATUS_SIE  = 1ull << 1;  // Interruptions autorisees en mode S
    constexpr std::uint64_t SSTATUS_SPIE = 1ull << 5;  // SIE d'avant la trappe
    constexpr std::uint64_t SSTATUS_SPP  = 1ull << 8;  // Mode d'origine : 0 = U, 1 = S
    constexpr std::uint64_t SSTATUS_SUM  = 1ull << 18; // Le mode S peut lire les pages U
    constexpr std::uint64_t SSTATUS_MXR  = 1ull << 19; // Les pages executables sont lisibles

    // ====================================================
    // SIE / SIP — interruptions autorisees et en attente
    // ====================================================

    constexpr std::uint64_t SIE_SSIE = 1ull << 1; // Interruption logicielle
    constexpr std::uint64_t SIE_STIE = 1ull << 5; // Minuterie
    constexpr std::uint64_t SIE_SEIE = 1ull << 9; // Peripherique externe (PLIC)

    // ====================================================
    // SCAUSE — cause de la trappe
    // ====================================================

    /// Bit de poids fort : 1 = interruption asynchrone, 0 = exception synchrone.
    constexpr std::uint64_t SCAUSE_INTERRUPT = 1ull << 63;

    constexpr std::uint64_t CauseCode(std::uint64_t scause) {
        return scause & ~SCAUSE_INTERRUPT;
    }

    constexpr bool IsInterrupt(std::uint64_t scause) {
        return (scause & SCAUSE_INTERRUPT) != 0;
    }

    /// Causes d'interruption (bit 63 arme).
    constexpr std::uint64_t INTERRUPT_SOFTWARE = 1;
    constexpr std::uint64_t INTERRUPT_TIMER    = 5;
    constexpr std::uint64_t INTERRUPT_EXTERNAL = 9;

    /// Causes d'exception (bit 63 efface).
    constexpr std::uint64_t EXCEPTION_INSTRUCTION_MISALIGNED = 0;
    constexpr std::uint64_t EXCEPTION_INSTRUCTION_FAULT      = 1;
    constexpr std::uint64_t EXCEPTION_ILLEGAL_INSTRUCTION    = 2;
    constexpr std::uint64_t EXCEPTION_BREAKPOINT             = 3;
    constexpr std::uint64_t EXCEPTION_LOAD_MISALIGNED        = 4;
    constexpr std::uint64_t EXCEPTION_LOAD_FAULT             = 5;
    constexpr std::uint64_t EXCEPTION_STORE_MISALIGNED       = 6;
    constexpr std::uint64_t EXCEPTION_STORE_FAULT            = 7;
    constexpr std::uint64_t EXCEPTION_ECALL_FROM_USER        = 8;
    constexpr std::uint64_t EXCEPTION_ECALL_FROM_SUPERVISOR  = 9;
    constexpr std::uint64_t EXCEPTION_INSTRUCTION_PAGE_FAULT = 12;
    constexpr std::uint64_t EXCEPTION_LOAD_PAGE_FAULT        = 13;
    constexpr std::uint64_t EXCEPTION_STORE_PAGE_FAULT       = 15;

    // ====================================================
    // SATP — racine de la pagination
    // ====================================================

    // satp concentre en un seul registre ce que x86 repartit entre CR3 et CR4 :
    // le mode de traduction, l'identifiant d'espace d'adressage et la racine.
    constexpr std::uint64_t SATP_MODE_SHIFT = 60;
    constexpr std::uint64_t SATP_MODE_BARE  = 0ull << SATP_MODE_SHIFT; // Pas de traduction
    constexpr std::uint64_t SATP_MODE_SV39  = 8ull << SATP_MODE_SHIFT; // 3 niveaux, VA 39 bits
    constexpr std::uint64_t SATP_MODE_SV48  = 9ull << SATP_MODE_SHIFT; // 4 niveaux, VA 48 bits

    /// La racine est stockee sous forme de numero de page physique (PPN).
    constexpr std::uint64_t SATP_PPN_MASK = (1ull << 44) - 1;

    constexpr std::uint64_t MakeSatp(std::uint64_t mode, std::uint64_t root_physical) {
        return mode | ((root_physical >> 12) & SATP_PPN_MASK);
    }

    // ====================================================
    // ENTREES DE TABLE DE PAGES (identiques aux 3 niveaux de Sv39)
    // ====================================================

    constexpr std::uint64_t PTE_VALID    = 1ull << 0;
    constexpr std::uint64_t PTE_READ     = 1ull << 1;
    constexpr std::uint64_t PTE_WRITE    = 1ull << 2;
    constexpr std::uint64_t PTE_EXECUTE  = 1ull << 3;
    constexpr std::uint64_t PTE_USER     = 1ull << 4;
    constexpr std::uint64_t PTE_GLOBAL   = 1ull << 5;
    constexpr std::uint64_t PTE_ACCESSED = 1ull << 6; // Sans lui, certains coeurs fautent
    constexpr std::uint64_t PTE_DIRTY    = 1ull << 7; // Idem a la premiere ecriture

    /// Une entree dont R, W et X sont nuls designe une table du niveau inferieur.
    constexpr std::uint64_t PTE_PERMISSIONS = PTE_READ | PTE_WRITE | PTE_EXECUTE;

    constexpr bool IsLeaf(std::uint64_t entry) {
        return (entry & PTE_PERMISSIONS) != 0;
    }

    /// Le PPN occupe les bits 10..53 de l'entree, et non l'adresse elle-meme.
    constexpr std::uint64_t PTE_PPN_SHIFT = 10;

    constexpr std::uint64_t PhysicalToPte(std::uint64_t physical) {
        return (physical >> 12) << PTE_PPN_SHIFT;
    }

    constexpr std::uint64_t PteToPhysical(std::uint64_t entry) {
        return ((entry >> PTE_PPN_SHIFT) & ((1ull << 44) - 1)) << 12;
    }

    /**
     * @brief Base des numéros de vecteur attribués aux causes locales.
     *
     * La table de gestionnaires de HAL::Interrupt est indexée par source PLIC ;
     * les causes locales (minuterie, logicielle, externe) n'y ont pas de numéro
     * naturel et sont décalées au-delà des sources réellement câblées.
     */
    constexpr std::uint32_t LOCAL_VECTOR_BASE = 128;

    /// Base des numéros de vecteur attribués aux exceptions synchrones.
    constexpr std::uint32_t EXCEPTION_VECTOR_BASE = 192;

    // ====================================================
    // BARRIERES
    // ====================================================

    /// Invalide le TLB pour toutes les adresses et tous les espaces.
    inline void FlushTlbAll() {
        asm volatile("sfence.vma zero, zero" : : : "memory");
    }

    /// Invalide l'entree de TLB associee a une adresse virtuelle.
    inline void FlushTlbPage(std::uint64_t virtual_address) {
        asm volatile("sfence.vma %0, zero" : : "r"(virtual_address) : "memory");
    }

    /// Serialise les acces memoire vis-a-vis des peripheriques.
    inline void MemoryFence() {
        asm volatile("fence iorw, iorw" : : : "memory");
    }

} // namespace riscv64
