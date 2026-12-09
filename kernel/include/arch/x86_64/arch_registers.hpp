#pragma once

/**
 * @brief Registres de contrôle, MSR, TSS et sélecteurs de segment du x86_64.
 *
 * Complète arch_descriptors.hpp, qui décrit le format des tables (GDT/IDT) :
 * ce fichier-ci décrit l'état du processeur lui-même.
 */

#include <cstdint>

#include "arch_descriptors.hpp"

namespace x86_64 {

    // ====================================================
    // TASK STATE SEGMENT (TSS) 64-bits
    // ====================================================

    // En mode long, la TSS ne sert plus au multitâche matériel : elle ne fournit
    // que les piles de changement de privilège (RSP0..2) et les piles
    // d'interruption dédiées (IST1..7), indispensables pour traiter une double
    // faute sur une pile saine.
    struct [[gnu::packed]] TaskStateSegment {
        std::uint32_t reserved0;
        std::uint64_t rsp[3];       // Piles des Ring 0, 1 et 2
        std::uint64_t reserved1;
        std::uint64_t ist[7];       // Interrupt Stack Table 1..7
        std::uint64_t reserved2;
        std::uint16_t reserved3;
        std::uint16_t io_map_base;  // Offset du bitmap d'E/S (>= taille de la TSS = désactivé)
    };

    // Descripteur système 64 bits (TSS/LDT) : occupe deux entrées GDT consécutives.
    struct [[gnu::packed]] SystemDescriptor {
        std::uint16_t limit_low;
        std::uint16_t base_low;
        std::uint8_t  base_mid;
        std::uint8_t  access;
        std::uint8_t  granularity;
        std::uint8_t  base_high;
        std::uint32_t base_upper;   // Bits 32..63 de l'adresse
        std::uint32_t reserved;
    };

    constexpr std::uint8_t GDT_ACCESS_TSS_AVAILABLE = 0x09; // Type d'un TSS 64 bits inactif

    // ====================================================
    // SÉLECTEURS DE SEGMENT (index * 8 | RPL)
    // ====================================================

    constexpr std::uint16_t SELECTOR_NULL        = 0x00;
    constexpr std::uint16_t SELECTOR_KERNEL_CODE = 0x08;
    constexpr std::uint16_t SELECTOR_KERNEL_DATA = 0x10;
    constexpr std::uint16_t SELECTOR_USER_DATA   = 0x18 | Ring3;
    constexpr std::uint16_t SELECTOR_USER_CODE   = 0x20 | Ring3;
    constexpr std::uint16_t SELECTOR_TSS         = 0x28;

    // Index IST réservé au gestionnaire de double faute.
    constexpr std::uint8_t IST_DOUBLE_FAULT = 1;

    // ====================================================
    // MODEL SPECIFIC REGISTERS
    // ====================================================

    constexpr std::uint32_t MSR_EFER = 0xC0000080;
    constexpr std::uint32_t MSR_IA32_PAT = 0x277;

    constexpr std::uint64_t EFER_SCE = 1ull << 0;  // System Call Extensions
    constexpr std::uint64_t EFER_LME = 1ull << 8;  // Long Mode Enable
    constexpr std::uint64_t EFER_LMA = 1ull << 10; // Long Mode Active (lecture seule)
    constexpr std::uint64_t EFER_NXE = 1ull << 11; // No-Execute Enable

    inline std::uint64_t ReadMsr(std::uint32_t msr) {
        std::uint32_t low  = 0;
        std::uint32_t high = 0;
        asm volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
        return (static_cast<std::uint64_t>(high) << 32) | low;
    }

    inline void WriteMsr(std::uint32_t msr, std::uint64_t value) {
        const auto low  = static_cast<std::uint32_t>(value);
        const auto high = static_cast<std::uint32_t>(value >> 32);
        asm volatile("wrmsr" : : "a"(low), "d"(high), "c"(msr));
    }

    // ====================================================
    // REGISTRES DE CONTRÔLE
    // ====================================================

    constexpr std::uint64_t CR0_PE = 1ull << 0;  // Protection Enable
    constexpr std::uint64_t CR0_WP = 1ull << 16; // Write Protect (le Ring 0 respecte le read-only)
    constexpr std::uint64_t CR0_PG = 1ull << 31; // Paging

    constexpr std::uint64_t CR4_PAE = 1ull << 5; // Physical Address Extension
    constexpr std::uint64_t CR4_PGE = 1ull << 7; // Page Global Enable

    constexpr std::uint64_t RFLAGS_IF = 1ull << 9; // Interrupt Enable Flag

    inline std::uint64_t ReadCr0() {
        std::uint64_t value;
        asm volatile("mov %%cr0, %0" : "=r"(value));
        return value;
    }

    inline void WriteCr0(std::uint64_t value) {
        asm volatile("mov %0, %%cr0" : : "r"(value) : "memory");
    }

    /// CR2 contient l'adresse linéaire qui a déclenché la dernière #PF.
    inline std::uint64_t ReadCr2() {
        std::uint64_t value;
        asm volatile("mov %%cr2, %0" : "=r"(value));
        return value;
    }

    inline std::uint64_t ReadCr3() {
        std::uint64_t value;
        asm volatile("mov %%cr3, %0" : "=r"(value));
        return value;
    }

    inline void WriteCr3(std::uint64_t value) {
        asm volatile("mov %0, %%cr3" : : "r"(value) : "memory");
    }

    inline std::uint64_t ReadCr4() {
        std::uint64_t value;
        asm volatile("mov %%cr4, %0" : "=r"(value));
        return value;
    }

    inline void WriteCr4(std::uint64_t value) {
        asm volatile("mov %0, %%cr4" : : "r"(value) : "memory");
    }

    inline std::uint64_t ReadRflags() {
        std::uint64_t value;
        asm volatile("pushfq\n\tpopq %0" : "=r"(value) : : "memory");
        return value;
    }

} // namespace x86_64
