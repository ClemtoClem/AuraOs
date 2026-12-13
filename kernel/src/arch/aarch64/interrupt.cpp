/**
 * @file interrupt_2.cpp
 * @brief Gestion des interruptions matérielles et logicielles pour AArch64.
 */
#include "hal/interrupt.hpp"

#include "arch/aarch64/arch_registers.hpp"
#include "exceptions.hpp"
#include "gic.hpp"
#include "hal/cpu.hpp"
#include "kernel/panic.hpp"
#include "sched/preempt.hpp"
#include "cpu/statistics.hpp"

namespace HAL::Interrupt {

namespace {

    Handler g_handlers[VECTOR_COUNT] = {};

    /**
     * @brief Libellé lisible d'une classe d'exception ESR_EL1, pour les paniques.
     * @param exception_class Classe d'exception ESR.
     * @return Description textuelle.
     */
    const char* ExceptionClassName(std::uint64_t exception_class) {
        switch (exception_class) {
        case aarch64::EC_UNKNOWN:           return "Cause inconnue (instruction illégale ?)";
        case aarch64::EC_SVC_A64:           return "Appel système (SVC)";
        case aarch64::EC_INSTRUCTION_ABORT: return "Abort d'instruction (faute de page)";
        case aarch64::EC_PC_ALIGNMENT:      return "PC non aligné";
        case aarch64::EC_DATA_ABORT_LOWER:  return "Abort de données depuis EL0";
        case aarch64::EC_DATA_ABORT_SAME:   return "Abort de données en EL1";
        case aarch64::EC_SP_ALIGNMENT:      return "Pile non alignée";
        case aarch64::EC_BRK_A64:           return "Point d'arrêt logiciel (BRK)";
        default:                            return "Exception synchrone";
        }
    }

    /**
     * @brief Construit le contexte d'interruption (Frame) à partir des registres.
     * @param registers Pointeur vers la structure de registres bas niveau.
     * @param vector Numéro de vecteur ou d'interruption.
     * @return Structure Frame complétée.
     */
    Frame BuildFrame(aarch64::Registers* registers, std::uint64_t vector) {
        return Frame{
            .vector        = vector,
            .error_code    = registers->esr,
            .instruction   = registers->elr,
            .stack_pointer = registers->sp,
            .flags         = registers->spsr,
            .fault_address = registers->far,
            .registers     = registers,
        };
    }

    /**
     * @brief Vérifie si le type d'exception correspond à une IRQ matérielle.
     * @param kind Type d'exception brut.
     * @return Vrai s'il s'agit d'une IRQ.
     */
    bool IsIrqKind(aarch64::ExceptionKind kind) {
        return kind == aarch64::ExceptionKind::CurrentSp0Irq ||
               kind == aarch64::ExceptionKind::CurrentSpxIrq ||
               kind == aarch64::ExceptionKind::LowerA64Irq ||
               kind == aarch64::ExceptionKind::LowerA32Irq;
    }

} /* namespace */

bool Init(void) {
    for (auto& handler : g_handlers) {
        handler = nullptr;
    }

    return aarch64::GIC::Init();
}

bool InitLocal(void) {
    // Le distributeur est commun à la machine ; l'interface CPU du GIC est
    // bancarisée par cœur, et celle d'un cœur réveillé est au repos.
    aarch64::GIC::InitLocal();
    return true;
}

bool InitRouting(void) {
    // Rien à faire. Le GIC de la machine `virt` vit à 0x0800'0000, sous la
    // limite de la fenêtre de périphériques que l'espace du noyau projette à
    // l'identique : il est atteignable dès `Init`, et le routage établi alors
    // est déjà le définitif. C'est le x86_64, dont le Local APIC et l'IO-APIC
    // sont bien au-delà de cette fenêtre, qui impose cette seconde phase.
    return true;
}

const char* ControllerName(void) {
    return aarch64::GIC::VersionName();
}

bool Register(std::uint32_t vector, Handler handler) {
    if (vector >= VECTOR_COUNT) {
        return false;
    }

    const CPU::InterruptGuard guard;
    g_handlers[vector] = handler;
    return true;
}

bool Unregister(std::uint32_t vector) {
    return Register(vector, nullptr);
}

std::uint32_t ToVector(std::uint32_t irq) {
    // Le GIC nomme déjà ses sources par un INTID unique : les IRQ portables
    // sont traduites vers l'INTID correspondant de la machine `virt`.
    switch (irq) {
    case IRQ_TIMER:  return aarch64::GIC::INTID_VIRTUAL_TIMER;
    case IRQ_SERIAL: return aarch64::GIC::INTID_FIRST_SPI + 1; // PL011 = SPI 1
    default:         return aarch64::GIC::INTID_FIRST_SPI + irq;
    }
}

void Mask(std::uint32_t irq) {
    aarch64::GIC::Disable(ToVector(irq));
}

void Unmask(std::uint32_t irq) {
    aarch64::GIC::Enable(ToVector(irq));
}

void EndOfInterrupt(std::uint32_t irq) {
    aarch64::GIC::EndOfInterrupt(ToVector(irq));
}

} /* namespace HAL::Interrupt */

extern "C" void aarch64_ExceptionDispatch(aarch64::Registers* registers) {
    using namespace HAL::Interrupt;
    ::aura::kernel::cpu::NoteInterrupt();

    const auto kind = static_cast<aarch64::ExceptionKind>(registers->kind);

    // --- Interruptions matérielles ---
    if (IsIrqKind(kind)) {
        // Le GIC peut avoir plusieurs sources en attente : on vide la file avant
        // de rendre la main, sinon les suivantes attendraient l'IRQ d'après.
        for (;;) {
            const std::uint32_t intid = aarch64::GIC::Acknowledge();
            if (intid == aarch64::GIC::INTID_SPURIOUS) {
                break;
            }

            if (intid < VECTOR_COUNT) {
                if (Handler handler = g_handlers[intid]; handler != nullptr) {
                    const Frame frame = BuildFrame(registers, intid);
                    handler(frame);
                }
            }

            // L'EOI doit être envoyé même sans gestionnaire, faute de quoi le
            // GIC considère l'interruption comme toujours active et n'en
            // signalera plus aucune.
            aarch64::GIC::EndOfInterrupt(intid);
        }

        // File du GIC vidée : point de bascule sûr si un tick l'a demandé.
        aura::kernel::sched::OnInterruptReturn();
        return;
    }

    // --- FIQ : non utilisées par ce noyau, mais on ne les laisse pas passer
    //     silencieusement en boucle. ---
    if (kind == aarch64::ExceptionKind::CurrentSp0Fiq ||
        kind == aarch64::ExceptionKind::CurrentSpxFiq ||
        kind == aarch64::ExceptionKind::LowerA64Fiq ||
        kind == aarch64::ExceptionKind::LowerA32Fiq) {
        aura::kernel::PanicFrame("FIQ inattendue", BuildFrame(registers, registers->kind));
    }

    // --- Exceptions synchrones et SError ---
    const std::uint64_t exception_class = aarch64::EsrExceptionClass(registers->esr);
    const std::uint64_t vector = aarch64::EXCEPTION_VECTOR_BASE + exception_class;

    // Un gestionnaire peut être enregistré sur la classe d'exception, ce qui
    // permettra plus tard de brancher les appels système sans toucher au
    // répartiteur.
    if (vector < VECTOR_COUNT) {
        if (Handler handler = g_handlers[vector]; handler != nullptr) {
            const Frame frame = BuildFrame(registers, vector);
            handler(frame);
            return;
        }
    }

    aura::kernel::PanicFrame(ExceptionClassName(exception_class),
                       BuildFrame(registers, vector));
}