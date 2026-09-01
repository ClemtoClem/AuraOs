#include "hal/interrupt.hpp"

#include "arch/x86_64/arch_registers.hpp"
#include "hal/cpu.hpp"
#include "idt.hpp"
#include "kernel/panic.hpp"
#include "pic.hpp"

namespace HAL::Interrupt {

namespace {

    Handler g_handlers[VECTOR_COUNT] = {};

    /// Libellés des 32 exceptions architecturales, pour les messages de panique.
    const char* const EXCEPTION_NAMES[32] = {
        "#DE Division par zero",
        "#DB Debug",
        "NMI Interruption non masquable",
        "#BP Point d'arret",
        "#OF Depassement",
        "#BR Borne depassee",
        "#UD Opcode invalide",
        "#NM Coprocesseur indisponible",
        "#DF Double faute",
        "Depassement de segment du coprocesseur",
        "#TS Segment de tache invalide",
        "#NP Segment absent",
        "#SS Faute de pile",
        "#GP Faute de protection generale",
        "#PF Faute de page",
        "Reserve",
        "#MF Erreur en virgule flottante x87",
        "#AC Verification d'alignement",
        "#MC Verification machine",
        "#XM Exception SIMD",
        "#VE Exception de virtualisation",
        "#CP Verification du controle de flux",
        "Reserve", "Reserve", "Reserve", "Reserve", "Reserve", "Reserve",
        "#HV Injection hyperviseur",
        "#VC Communication VMM",
        "#SX Exception de securite",
        "Reserve",
    };

    /// Traduit le bloc de registres x86 en Frame portable pour les gestionnaires.
    Frame BuildFrame(x86_64::Registers* registers) {
        return Frame{
            .vector        = registers->vector,
            .error_code    = registers->error_code,
            .instruction   = registers->rip,
            .stack_pointer = registers->rsp,
            .flags         = registers->rflags,
            // CR2 n'à de sens que pour une faute de page, et doit être lu avant
            // qu'une seconde faute ne l'écrase.
            .fault_address = (registers->vector == 14) ? x86_64::ReadCr2() : 0,
            .registers     = registers,
        };
    }

} /* namespace */

bool Init(void) {
    // La table des gestionnaires est partagee par tous les cœurs : elle ne se
    // remet a zero qu'une fois, depuis le cœur d'amorçage.
    for (auto& handler : g_handlers) {
        handler = nullptr;
    }

    if (!x86_64::IDT::Init()) {
        return false;
    }

    // Le PIC est un peripherique unique de la machine, non un registre de cœur.
    x86_64::PIC::Init();
    return true;
}

bool InitLocal(void) {
    // L'IDT est batie une fois, mais chaque cœur doit charger son registre
    // IDTR : celui d'un cœur fraichement reveille est nul.
    x86_64::IDT::Load();
    return true;
}

bool Register(std::uint32_t vector, Handler handler) {
    if (vector >= VECTOR_COUNT) {
        return false;
    }

    // Le remplacement d'un gestionnaire doit être atomique vis-à-vis d'une
    // interruption qui surviendrait au même instant sur ce vecteur.
    const CPU::InterruptGuard guard;
    g_handlers[vector] = handler;
    return true;
}

bool Unregister(std::uint32_t vector) {
    return Register(vector, nullptr);
}

std::uint32_t ToVector(std::uint32_t irq) {
    return x86_64::PIC::VECTOR_BASE + irq;
}

void Mask(std::uint32_t irq) {
    x86_64::PIC::Mask(static_cast<std::uint8_t>(irq));
}

void Unmask(std::uint32_t irq) {
    x86_64::PIC::Unmask(static_cast<std::uint8_t>(irq));
}

void EndOfInterrupt(std::uint32_t irq) {
    x86_64::PIC::EndOfInterrupt(static_cast<std::uint8_t>(irq));
}

} /* namespace HAL::Interrupt */

extern "C" void x86_64_InterruptDispatch(x86_64::Registers* registers) {
    using namespace HAL::Interrupt;

    const auto vector = static_cast<std::uint32_t>(registers->vector);

    // --- Lignes matérielles (IRQ 0..15 remappées sur les vecteurs 32..47) ---
    const bool is_hardware_irq = vector >= x86_64::PIC::VECTOR_BASE &&
                                 vector <  x86_64::PIC::VECTOR_BASE + x86_64::PIC::IRQ_COUNT;

    if (is_hardware_irq) {
        const auto irq = static_cast<std::uint8_t>(vector - x86_64::PIC::VECTOR_BASE);

        // Une interruption fantôme ne correspond à aucun périphérique : la
        // traiter enverrait un EOI de trop et désynchroniserait le PIC.
        if (x86_64::PIC::IsSpurious(irq)) {
            return;
        }

        if (Handler handler = g_handlers[vector]; handler != nullptr) {
            const Frame frame = BuildFrame(registers);
            handler(frame);
        }

        x86_64::PIC::EndOfInterrupt(irq);
        return;
    }

    // --- Exceptions et interruptions logicielles ---
    if (Handler handler = g_handlers[vector]; handler != nullptr) {
        const Frame frame = BuildFrame(registers);
        handler(frame);
        return;
    }

    // Sans gestionnaire, une exception du processeur est fatale : continuer
    // rejouerait indéfiniment l'instruction fautive.
    if (vector < 32) {
        const Frame frame = BuildFrame(registers);
        kernel::PanicFrame(EXCEPTION_NAMES[vector], frame);
    }

    // Une interruption logicielle non réclamée est simplement ignorée.
}
