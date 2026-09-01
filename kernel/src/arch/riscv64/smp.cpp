#include "arch/riscv64/smp.hpp"

#include "arch/riscv64/arch_registers.hpp"
#include "cpu/ipi.hpp"
#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"
#include "sbi.hpp"

namespace riscv64 {

using namespace riscv64;

extern "C" void riscv64_secondary_entry();

namespace {

    /// Extension « HSM » (Hart State Management) du firmware SBI.
    constexpr std::uint64_t EXTENSION_HSM = 0x48534D;   // "HSM"
    constexpr std::uint64_t HSM_HART_START = 0;

    /// Extension « sPI » : envoi d'interruptions logicielles entre harts.
    constexpr std::uint64_t EXTENSION_IPI = 0x735049;   // "sPI"
    constexpr std::uint64_t IPI_SEND      = 0;

    /// Vecteur sous lequel le repartiteur presente l'interruption logicielle.
    constexpr std::uint32_t SOFTWARE_VECTOR =
        LOCAL_VECTOR_BASE + INTERRUPT_SOFTWARE;

    /**
     * @brief Gestionnaire de l'interruption logicielle.
     *
     * L'acquittement doit venir **en premier** : le bit SSIP reste arme tant
     * qu'on ne l'efface pas, et le hart reprendrait l'interruption en boucle
     * sans jamais executer la suite.
     */
    void OnSoftwareInterrupt(const HAL::Interrupt::Frame&) {
        RISCV_CLEAR_CSR("sip", SIE_SSIE);
        kernel::ServiceIpi();
    }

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

bool Smp::InitialiseIpi() {
    if (!SBI::ProbeExtension(EXTENSION_IPI)) {
        return false;
    }

    // Le gestionnaire est commun a tous les harts : l'enregistrer deux fois est
    // sans effet, et cela evite d'avoir a distinguer le hart d'amorcage.
    return HAL::Interrupt::Register(SOFTWARE_VECTOR, &OnSoftwareInterrupt);
}

void Smp::SendIpi(kernel::HardwareCpuId target) {
    // Le masque est relatif a `base` : un seul bit, decale de zero, designe
    // exactement le hart vise.
    (void)SBI::Call(EXTENSION_IPI, IPI_SEND, 1ull, target.Value());
}

kernel::HardwareCpuId Smp::CurrentHardwareId() {
    return kernel::HardwareCpuId{HAL::CPU::CoreId()};
}

} /* namespace riscv64 */
