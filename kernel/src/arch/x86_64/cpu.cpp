#include "hal/cpu.hpp"

#include "arch/x86_64/arch_registers.hpp"
#include "arch/x86_64/cpuid.hpp"
#include "arch/x86_64/msr.hpp"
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

    /// Chaîne de modèle assemblée par CPUID, complétée par un '\0' final.
    char g_vendor[49] = "inconnu";
    bool g_vendor_detected = false;

} /* namespace */

bool Init(void) {
    (void)VendorName();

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
    return x86_64::Cpuid::InitialApicId();
}

void SetLocal(void* pointer) {
    x86_64::Msr::Write(x86_64::MsrNumber::GsBase,
                       reinterpret_cast<std::uint64_t>(pointer));
}

void* GetLocal(void) {
    return reinterpret_cast<void*>(x86_64::Msr::Read(x86_64::MsrNumber::GsBase));
}

const char* VendorName(void) {
    // La détection se fait à la demande : VendorName peut être appelée pour la
    // bannière de démarrage avant même que CPU::Init n'ait eu lieu.
    if (!g_vendor_detected) {
        g_vendor_detected = true;
        (void)x86_64::Cpuid::BrandString(g_vendor);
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
