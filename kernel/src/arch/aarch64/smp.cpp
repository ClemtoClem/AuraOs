#include "arch/aarch64/smp.hpp"

#include "arch/aarch64/arch_registers.hpp"
#include "hal/cpu.hpp"

namespace aarch64 {

extern "C" void aarch64_secondary_entry();

namespace {

    /// Identifiant de fonction PSCI, variante 64 bits.
    constexpr std::uint64_t PSCI_CPU_ON = 0xC400'0003;

    /// Codes de retour PSCI. Zero vaut succes ; les autres sont negatifs.
    constexpr long PSCI_SUCCESS       = 0;
    constexpr long PSCI_ALREADY_ON    = -4;

    Smp::Conduit g_conduit = Smp::Conduit::Unknown;

    /// Emet l'appel securise par le conduit declare.
    long Invoke(std::uint64_t function, std::uint64_t arg0, std::uint64_t arg1,
                std::uint64_t arg2) {
        register std::uint64_t x0 asm("x0") = function;
        register std::uint64_t x1 asm("x1") = arg0;
        register std::uint64_t x2 asm("x2") = arg1;
        register std::uint64_t x3 asm("x3") = arg2;

        if (g_conduit == Smp::Conduit::Smc) {
            asm volatile("smc #0"
                         : "+r"(x0)
                         : "r"(x1), "r"(x2), "r"(x3)
                         : "memory");
        } else {
            asm volatile("hvc #0"
                         : "+r"(x0)
                         : "r"(x1), "r"(x2), "r"(x3)
                         : "memory");
        }

        return static_cast<long>(x0);
    }

} /* namespace */

void Smp::SetConduit(Conduit conduit) {
    g_conduit = conduit;
}

Smp::Conduit Smp::CurrentConduit() {
    return g_conduit;
}

bool Smp::Prepare() {
    // Sans conduit declare, aucun appel n'est sur : emettre `smc` la ou le
    // firmware attend `hvc` arrete la machine sans diagnostic. Mieux vaut
    // renoncer au multi-cœur que de le tenter a l'aveugle.
    return g_conduit != Conduit::Unknown;
}

bool Smp::Start(kernel::HardwareCpuId hardware, kernel::memory::PhysicalAddress entry,
                kernel::memory::VirtualAddress stack_top) {
    // Le troisieme argument, « context_id », est rendu tel quel dans x0 au
    // point d'entree : c'est par lui que le cœur reveille apprend ou est sa
    // pile, n'ayant encore aucun moyen de la chercher.
    const long status = Invoke(PSCI_CPU_ON, hardware.Value(), entry.Value(),
                               stack_top.Value());

    return status == PSCI_SUCCESS || status == PSCI_ALREADY_ON;
}

kernel::memory::PhysicalAddress Smp::Trampoline() {
    // Le noyau est projete a l'identique : l'adresse du symbole est aussi son
    // adresse physique, la seule que le firmware sache honorer.
    return kernel::memory::PhysicalAddress{
        reinterpret_cast<std::uint64_t>(&aarch64_secondary_entry)};
}

kernel::HardwareCpuId Smp::CurrentHardwareId() {
    return kernel::HardwareCpuId{HAL::CPU::CoreId()};
}

} /* namespace aarch64 */
