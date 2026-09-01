#include "hal/cpu.hpp"

#include "arch/x86_64/arch_registers.hpp"
#include "gdt.hpp"
#include "hal/interrupt.hpp"
#include "hal/types.hpp"
#include "kernel/memory.hpp"

namespace HAL {

Architecture CurrentArchitecture() {
    return Architecture::X86_64;
}

const char* ArchitectureName() {
    return "x86_64";
}

} /* namespace HAL */

namespace HAL::CPU {

namespace {

    /// Nom du processeur assemblé par CPUID, complété par un '\0' final.
    char g_vendor[49] = "inconnu";
    bool g_vendor_detected = false;

    struct CpuidResult {
        std::uint32_t eax, ebx, ecx, edx;
    };

    CpuidResult Cpuid(std::uint32_t leaf) {
        CpuidResult result{};
        asm volatile("cpuid"
                     : "=a"(result.eax), "=b"(result.ebx),
                       "=c"(result.ecx), "=d"(result.edx)
                     : "a"(leaf), "c"(0));
        return result;
    }

    void DetectVendor() {
        g_vendor_detected = true;

        // Les feuilles 0x80000002..4 renvoient la chaîne complète du modèle,
        // 48 caractères répartis sur quatre registres par feuille.
        if (Cpuid(0x80000000).eax < 0x80000004) {
            // À défaut, la feuille 0 donne au moins l'identifiant du fondeur.
            const CpuidResult vendor = Cpuid(0);
            memcpy(&g_vendor[0], &vendor.ebx, 4);
            memcpy(&g_vendor[4], &vendor.edx, 4);
            memcpy(&g_vendor[8], &vendor.ecx, 4);
            g_vendor[12] = '\0';
            return;
        }

        for (std::uint32_t index = 0; index < 3; ++index) {
            const CpuidResult chunk = Cpuid(0x80000002 + index);
            memcpy(&g_vendor[index * 16 + 0],  &chunk.eax, 4);
            memcpy(&g_vendor[index * 16 + 4],  &chunk.ebx, 4);
            memcpy(&g_vendor[index * 16 + 8],  &chunk.ecx, 4);
            memcpy(&g_vendor[index * 16 + 12], &chunk.edx, 4);
        }
        g_vendor[48] = '\0';
    }

} /* namespace */

bool Init(void) {
    DetectVendor();

    // Remplace la GDT minimale de boot.asm par une table complète (segments
    // utilisateur + TSS), indispensable dès qu'on voudra du Ring 3.
    if (!x86_64::GDT::Init()) {
        return false;
    }

    // CR0.WP fait respecter les pages en lecture seule y compris au Ring 0 :
    // sans lui, une erreur du noyau pourrait écraser silencieusement du code.
    x86_64::WriteCr0(x86_64::ReadCr0() | x86_64::CR0_WP);

    return true;
}

void Halt() {
    // L'état de IF appartient à l'appelant : `hlt` avec les interruptions
    // masquées fige volontairement le cœur, ce dont HaltForever a besoin.
    asm volatile("hlt");
}

void HaltForever(void) {
    for (;;) {
        DisableInterrupts();
        asm volatile("hlt");
    }
}

void Relax(void) {
    asm volatile("pause");
}

std::uint64_t CoreId(void) {
    // Bits 24..31 d'EBX pour la feuille 1 : identifiant APIC local initial.
    return (Cpuid(1).ebx >> 24) & 0xFF;
}

/// Numero du MSR portant la base de GS pour le noyau.
static constexpr std::uint32_t IA32_GS_BASE = 0xC000'0101;

void SetLocal(void* pointer) {
    const auto value = reinterpret_cast<std::uint64_t>(pointer);
    asm volatile("wrmsr"
                 :
                 : "c"(IA32_GS_BASE), "a"(static_cast<std::uint32_t>(value)),
                   "d"(static_cast<std::uint32_t>(value >> 32)));
}

void* GetLocal(void) {
    std::uint32_t low  = 0;
    std::uint32_t high = 0;
    asm volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(IA32_GS_BASE));
    return reinterpret_cast<void*>((static_cast<std::uint64_t>(high) << 32) | low);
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
    std::uint32_t low  = 0;
    std::uint32_t high = 0;
    asm volatile("rdtsc" : "=a"(low), "=d"(high));
    return (static_cast<std::uint64_t>(high) << 32) | low;
}

bool InitInterrupts(void) {
    // L'IDT est chargée avec les interruptions masquées : une interruption reçue
    // entre `lidt` et la fin du remappage du PIC partirait sur un vecteur faux.
    DisableInterrupts();
    return Interrupt::Init();
}

void DisableInterrupts(void) {
    asm volatile("cli" : : : "memory");
}

void EnableInterrupts(void) {
    asm volatile("sti" : : : "memory");
}

bool AreInterruptsEnabled(void) {
    return (x86_64::ReadRflags() & x86_64::RFLAGS_IF) != 0;
}

} /* namespace HAL::CPU */
