#include "arch/aarch64/smp.hpp"

#include "arch/aarch64/arch_registers.hpp"
#include "cpu/ipi.hpp"
#include "gic.hpp"
#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"

namespace aarch64 {

extern "C" void aarch64_secondary_entry();

namespace {

    /// Identifiant de fonction PSCI, variante 64 bits.
    constexpr std::uint64_t PSCI_CPU_ON = 0xC400'0003;

    /// Codes de retour PSCI. Zéro vaut succès ; les autres sont négatifs.
    constexpr long PSCI_SUCCESS       = 0;
    constexpr long PSCI_ALREADY_ON    = -4;

    Smp::Conduit g_conduit = Smp::Conduit::Unknown;

    /// INTID réservé aux IPI du noyau, parmi les seize SGI disponibles.
    constexpr std::uint32_t IPI_SGI = 0;

    /**
     * @brief Gestionnaire de l'interruption logicielle.
     * @param frame Contexte d'interruption.
     */
    void OnSoftwareInterrupt(const HAL::Interrupt::Frame&) {
        aura::kernel::ServiceIpi();
    }

    /**
     * @brief Émet l'appel sécurisé par le conduit déclaré.
     * @param function Identifiant de la fonction PSCI.
     * @param arg0 Premier argument.
     * @param arg1 Second argument.
     * @param arg2 Troisième argument.
     * @return Code de retour de l'appel.
     */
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
    // Sans conduit déclaré, aucun appel n'est sûr : émettre `smc` là où le
    // firmware attend `hvc` arrête la machine sans diagnostic. Mieux vaut
    // renoncer au multi-cœur que de le tenter à l'aveugle.
    return g_conduit != Conduit::Unknown;
}

bool Smp::Start(aura::kernel::HardwareCpuId hardware, aura::kernel::memory::PhysicalAddress entry,
                aura::kernel::memory::VirtualAddress stack_top) {
    // Le troisième argument, « context_id », est rendu tel quel dans x0 au
    // point d'entrée : c'est par lui que le cœur réveillé apprend où est sa
    // pile, n'ayant encore aucun moyen de la chercher.
    const long status = Invoke(PSCI_CPU_ON, hardware.Value(), entry.Value(),
                               stack_top.Value());

    return status == PSCI_SUCCESS || status == PSCI_ALREADY_ON;
}

aura::kernel::memory::PhysicalAddress Smp::Trampoline() {
    // Le noyau est projeté à l'identique : l'adresse du symbole est aussi son
    // adresse physique, la seule que le firmware sache honorer.
    return aura::kernel::memory::PhysicalAddress{
        reinterpret_cast<std::uint64_t>(&aarch64_secondary_entry)};
}

bool Smp::InitialiseIpi() {
    // Les SGI sont bancarisées par cœur et déjà autorisées par le matériel :
    // il n'y a rien à armer dans le distributeur, seulement un gestionnaire à
    // poser.
    return HAL::Interrupt::Register(IPI_SGI, &OnSoftwareInterrupt);
}

void Smp::SendIpi(aura::kernel::HardwareCpuId target) {
    // Le champ de destinataires du GICv2 désigne l'interface CPU, numérotée de
    // zéro à sept — soit, sur cette machine, le champ Aff0 de l'affinité.
    GIC::SendSoftwareInterrupt(static_cast<std::uint32_t>(target.Value() & 0x7),
                               IPI_SGI);
}

aura::kernel::HardwareCpuId Smp::CurrentHardwareId() {
    return aura::kernel::HardwareCpuId{HAL::CPU::CoreId()};
}

} /* namespace aarch64 */