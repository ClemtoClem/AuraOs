#include "arch/riscv64/smp.hpp"

#include "hal/cpu.hpp"
#include "sbi.hpp"

namespace riscv64 {

extern "C" void riscv64_secondary_entry();

namespace {

    /// Extension « HSM » (Hart State Management) du firmware SBI.
    constexpr std::uint64_t EXTENSION_HSM = 0x48534D;   // "HSM"
    constexpr std::uint64_t HSM_HART_START = 0;

} /* namespace */

bool Smp::Prepare() {
    // Sans l'extension HSM, aucun hart secondaire n'est reveillable : le
    // firmware est la seule voie, un hart parque ne repondant a rien d'autre.
    return SBI::ProbeExtension(EXTENSION_HSM);
}

bool Smp::Start(kernel::HardwareCpuId hardware, kernel::memory::PhysicalAddress entry,
                kernel::memory::VirtualAddress stack_top) {
    // `opaque` est rendu tel quel dans a1 : c'est par lui que le hart reveille
    // apprend ou est sa pile, avant d'avoir de quoi la chercher.
    const auto result = SBI::Call(EXTENSION_HSM, HSM_HART_START, hardware.Value(),
                                  entry.Value(), stack_top.Value());
    return result.error == 0;
}

kernel::memory::PhysicalAddress Smp::Trampoline() {
    // Le noyau est projete a l'identique : l'adresse du symbole est aussi son
    // adresse physique, la seule que le firmware sache honorer.
    return kernel::memory::PhysicalAddress{
        reinterpret_cast<std::uint64_t>(&riscv64_secondary_entry)};
}

kernel::HardwareCpuId Smp::CurrentHardwareId() {
    return kernel::HardwareCpuId{HAL::CPU::CoreId()};
}

} /* namespace riscv64 */
