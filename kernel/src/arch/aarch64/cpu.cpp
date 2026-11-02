/**
 * @file cpu_2.cpp
 * @brief Gestion du processeur et de l'architecture AArch64.
 */
#include "hal/cpu.hpp"

#include "arch/aarch64/arch_registers.hpp"
#include "hal/interrupt.hpp"
#include "hal/types.hpp"
#include "kernel/memory.hpp"

namespace HAL {

Architecture CurrentArchitecture() {
    return Architecture::AArch64;
}

const char* ArchitectureName() {
    return "aarch64";
}

} /* namespace HAL */

namespace HAL::CPU {

namespace {

    char g_vendor[32] = "inconnu";
    bool g_vendor_detected = false;

    /**
     * @brief Codes d'implémenteur de MIDR_EL1 (bits 24..31), registre JEP106.
     * @param implementer Code de l'implémenteur.
     * @return Nom textuel du fabricant.
     */
    const char* ImplementerName(std::uint8_t implementer) {
        switch (implementer) {
            case 0x41: return "ARM";
            case 0x42: return "Broadcom";
            case 0x43: return "Cavium";
            case 0x44: return "DEC";
            case 0x46: return "Fujitsu";
            case 0x48: return "HiSilicon";
            case 0x4E: return "NVIDIA";
            case 0x51: return "Qualcomm";
            case 0x61: return "Apple";
            case 0x00: return "QEMU/générique";
            default:   return "inconnu";
        }
    }

    /**
     * @brief Numéro de pièce ARM (bits 4..15 de MIDR_EL1).
     * @param part Numéro de pièce.
     * @return Nom textuel du modèle.
     */
    const char* PartName(std::uint16_t part) {
        switch (part) {
            case 0xD03: return "Cortex-A53";
            case 0xD07: return "Cortex-A57";
            case 0xD08: return "Cortex-A72";
            case 0xD0B: return "Cortex-A76";
            case 0xD49: return "Neoverse-N2";
            default:    return "";
        }
    }

    /**
     * @brief Détecte le vendeur et le modèle du processeur.
     */
    void DetectVendor() {
        g_vendor_detected = true;

        const std::uint64_t midr = AARCH64_READ_SYSREG("midr_el1");

        const auto implementer = static_cast<std::uint8_t>((midr >> 24) & 0xFF);
        const auto part        = static_cast<std::uint16_t>((midr >> 4) & 0xFFF);

        const char* vendor = ImplementerName(implementer);
        const char* model  = PartName(part);

        std::size_t length = 0;
        for (const char* cursor = vendor; *cursor != '\0' && length < sizeof(g_vendor) - 1;
             ++cursor) {
            g_vendor[length++] = *cursor;
        }
        if (*model != '\0' && length < sizeof(g_vendor) - 2) {
            g_vendor[length++] = ' ';
            for (const char* cursor = model;
                 *cursor != '\0' && length < sizeof(g_vendor) - 1; ++cursor) {
                g_vendor[length++] = *cursor;
            }
        }
        g_vendor[length] = '\0';
    }

} /* namespace */

bool Init(void) {
    DetectVendor();

    // Le stub de démarrage nous a déjà placés en EL1 ; si ce n'est pas le cas,
    // rien de ce qui suit (VBAR_EL1, TTBR*_EL1, GIC) n'aurait d'effet.
    const std::uint64_t current_el = (AARCH64_READ_SYSREG("CurrentEL") >> 2) & 0x3;
    if (current_el != 1) {
        return false;
    }

    // Caches et vérifications d'alignement de pile actifs, MMU encore éteinte :
    // c'est InitialiseKernelSpace qui positionnera le bit M.
    std::uint64_t sctlr = AARCH64_READ_SYSREG("sctlr_el1");
    sctlr |= aarch64::SCTLR_EL1_RES1 | aarch64::SCTLR_I | aarch64::SCTLR_SA;
    sctlr &= ~aarch64::SCTLR_EE;  // Little-endian
    sctlr &= ~aarch64::SCTLR_A;   // Les accès non alignés restent tolérés
    AARCH64_WRITE_SYSREG("sctlr_el1", sctlr);

    return true;
}

void Halt() {
    // WFI suspend le cœur jusqu'à la prochaine interruption, même masquée par
    // DAIF : c'est ce qui permet à HaltForever de ne plus rien consommer.
    asm volatile("wfi");
}

void HaltForever(void) {
    for (;;) {
        DisableInterrupts();
        asm volatile("wfi");
    }
}

void Relax(void) {
    asm volatile("yield");
}

std::uint64_t CoreId(void) {
    // MPIDR_EL1 mélange aux quatre champs d'affinité des bits de statut (U, MT,
    // et le bit 31 toujours à un). Seule l'affinité identifie le cœur, et c'est
    // elle — et non le registre brut — que le Device Tree publie dans le `reg`
    // d'un nœud `cpu@N`. Aff0..Aff2 occupent les bits 0..23, Aff3 les bits
    // 32..39 : on les recolle en une valeur de 32 bits.
    const std::uint64_t mpidr = AARCH64_READ_SYSREG("mpidr_el1");

    return (mpidr & 0x00FF'FFFFull) | (((mpidr >> 32) & 0xFFull) << 24);
}

void SetLocal(void* pointer) {
    AARCH64_WRITE_SYSREG("tpidr_el1", reinterpret_cast<std::uint64_t>(pointer));
}

void* GetLocal(void) {
    return reinterpret_cast<void*>(AARCH64_READ_SYSREG("tpidr_el1"));
}

const char* VendorName(void) {
    // La détection se fait à la demande : VendorName peut être appelée pour la
    // bannière de démarrage avant même que CPU::Init n'ait eu lieu.
    if (!g_vendor_detected) {
        DetectVendor();
    }
    return g_vendor;
}

std::uint64_t Timestamp(void) {
    // Compteur physique du Generic Timer, monotone et commun à tous les cœurs.
    return AARCH64_READ_SYSREG("cntpct_el0");
}

bool InitInterrupts(void) {
    DisableInterrupts();

    // VBAR_EL1 a été armé par boot.S avant même l'entrée en C++ : une exception
    // survenant pendant l'initialisation doit déjà être rattrapable.
    return Interrupt::Init();
}

void DisableInterrupts(void) {
    // DAIFSet arme les masques : bit 1 du champ = I (IRQ), bit 0 = F (FIQ).
    asm volatile("msr daifset, #3" : : : "memory");
}

void EnableInterrupts(void) {
    asm volatile("msr daifclr, #3" : : : "memory");
}

bool AreInterruptsEnabled(void) {
    std::uint64_t daif;
    asm volatile("mrs %0, daif" : "=r"(daif));
    return (daif & aarch64::PSTATE_I) == 0;
}

} /* namespace HAL::CPU */