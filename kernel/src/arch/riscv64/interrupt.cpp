#include "hal/interrupt.hpp"

#include "arch/riscv64/arch_registers.hpp"
#include "hal/cpu.hpp"
#include "kernel/panic.hpp"
#include "plic.hpp"
#include "sched/preempt.hpp"
#include "cpu/statistics.hpp"
#include "trap.hpp"

namespace HAL::Interrupt {

namespace {

    Handler g_handlers[VECTOR_COUNT] = {};

    /**
     * @brief Retourne le libellé lisible d'une cause d'exception.
     * @param cause Code de la cause de l'exception.
     * @return Chaîne de caractères décrivant l'exception.
     */
    const char* ExceptionName(std::uint64_t cause) {
        switch (cause) {
            case riscv64::EXCEPTION_INSTRUCTION_MISALIGNED: return "Instruction non alignée";
            case riscv64::EXCEPTION_INSTRUCTION_FAULT:      return "Accès instruction interdit";
            case riscv64::EXCEPTION_ILLEGAL_INSTRUCTION:    return "Instruction illégale";
            case riscv64::EXCEPTION_BREAKPOINT:             return "Point d'arrêt (ebreak)";
            case riscv64::EXCEPTION_LOAD_MISALIGNED:        return "Lecture non alignée";
            case riscv64::EXCEPTION_LOAD_FAULT:             return "Accès en lecture interdit";
            case riscv64::EXCEPTION_STORE_MISALIGNED:       return "Écriture non alignée";
            case riscv64::EXCEPTION_STORE_FAULT:            return "Accès en écriture interdit";
            case riscv64::EXCEPTION_ECALL_FROM_USER:        return "Appel système depuis le mode U";
            case riscv64::EXCEPTION_ECALL_FROM_SUPERVISOR:  return "ecall depuis le mode S";
            case riscv64::EXCEPTION_INSTRUCTION_PAGE_FAULT: return "Faute de page (instruction)";
            case riscv64::EXCEPTION_LOAD_PAGE_FAULT:        return "Faute de page (lecture)";
            case riscv64::EXCEPTION_STORE_PAGE_FAULT:       return "Faute de page (écriture)";
            default:                                        return "Exception synchrone";
        }
    }

    Frame BuildFrame(riscv64::Registers* registers, std::uint64_t vector) {
        return Frame{
            .vector        = vector,
            .error_code    = registers->scause,
            .instruction   = registers->sepc,
            .stack_pointer = registers->x[riscv64::REG_SP],
            .flags         = registers->sstatus,
            // stval porte l'adresse fautive pour les fautes de page et d'accès,
            // l'instruction elle-même pour une instruction illégale.
            .fault_address = registers->stval,
            .registers     = registers,
        };
    }

} /* namespace */

bool Init(void) {
    // La table des gestionnaires est partagée par tous les harts : elle ne se
    // remet à zéro qu'une fois, depuis le hart d'amorçage.
    for (auto& handler : g_handlers) {
        handler = nullptr;
    }

    return InitLocal();
}

bool InitLocal(void) {
    // Chaque hart a son propre contexte PLIC et ses propres CSR : c'est
    // entièrement du travail local.
    if (!riscv64::PLIC::Init(CPU::CoreId())) {
        return false;
    }

    // Les trois sources locales sont autorisées au niveau du cœur ; ce sont le
    // PLIC et le firmware qui décident ensuite ce qui remonte réellement.
    RISCV_SET_CSR("sie", riscv64::SIE_SSIE | riscv64::SIE_STIE | riscv64::SIE_SEIE);

    return true;
}

bool InitRouting(void) {
    // Rien à faire. Le PLIC de la machine `virt` vit à 0x0C00'0000, sous la
    // limite de la fenêtre de périphériques que l'espace du noyau projette à
    // l'identique : il est atteignable dès `Init`, et le routage établi alors
    // est déjà le définitif. C'est le x86_64, dont le Local APIC et l'IO-APIC
    // sont bien au-delà de cette fenêtre, qui impose cette seconde phase.
    return true;
}

const char* ControllerName(void) {
    // Le PLIC pour les périphériques ; la minuterie et les IPI, eux, arrivent
    // directement au hart sous forme de causes locales.
    return "PLIC + causes locales";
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
    switch (irq) {
    case IRQ_TIMER:
        // La minuterie n'est pas une source du PLIC : elle arrive directement au
        // cœur sous la forme de la cause locale 5.
        return riscv64::LOCAL_VECTOR_BASE + riscv64::INTERRUPT_TIMER;

    case IRQ_SERIAL:
        return riscv64::PLIC::SOURCE_UART0;

    default:
        // Les autres IRQ portables sont interprétées comme des sources PLIC.
        return irq;
    }
}

void Mask(std::uint32_t irq) {
    const std::uint32_t vector = ToVector(irq);

    if (vector >= riscv64::LOCAL_VECTOR_BASE) {
        // Cause locale : c'est le CSR sie qui l'autorise, pas le PLIC.
        const std::uint64_t bit = 1ull << (vector - riscv64::LOCAL_VECTOR_BASE);
        RISCV_CLEAR_CSR("sie", bit);
        return;
    }

    riscv64::PLIC::Disable(vector);
}

void Unmask(std::uint32_t irq) {
    const std::uint32_t vector = ToVector(irq);

    if (vector >= riscv64::LOCAL_VECTOR_BASE) {
        const std::uint64_t bit = 1ull << (vector - riscv64::LOCAL_VECTOR_BASE);
        RISCV_SET_CSR("sie", bit);
        return;
    }

    riscv64::PLIC::Enable(vector);
}

void EndOfInterrupt(std::uint32_t irq) {
    const std::uint32_t vector = ToVector(irq);

    // Une cause locale n'a rien à acquitter auprès d'un contrôleur : elle
    // s'efface en traitant sa source (réarmement de la minuterie, par exemple).
    if (vector < riscv64::LOCAL_VECTOR_BASE) {
        riscv64::PLIC::Complete(vector);
    }
}

} /* namespace HAL::Interrupt */

extern "C" void riscv64_TrapDispatch(riscv64::Registers* registers) {
    using namespace HAL::Interrupt;
    ::aura::kernel::cpu::NoteInterrupt();

    const std::uint64_t scause = registers->scause;
    const std::uint64_t cause  = riscv64::CauseCode(scause);

    // --- Interruptions asynchrones ---
    if (riscv64::IsInterrupt(scause)) {
        // Une interruption externe ne dit pas d'elle-même quel périphérique l'a
        // levée : il faut la réclamer auprès du PLIC.
        if (cause == riscv64::INTERRUPT_EXTERNAL) {
            for (;;) {
                const std::uint32_t source = riscv64::PLIC::Claim();
                if (source == riscv64::PLIC::SOURCE_NONE) {
                    break;
                }

                if (source < VECTOR_COUNT) {
                    if (Handler handler = g_handlers[source]; handler != nullptr) {
                        handler(BuildFrame(registers, source));
                    }
                }

                // Le PLIC doit être acquitté même sans gestionnaire, sinon il
                // considère la source comme toujours en service et n'en
                // signalera plus aucune.
                riscv64::PLIC::Complete(source);
            }

            // File du PLIC vidée : point de bascule sûr si un tick l'a demandé.
            aura::kernel::sched::OnInterruptReturn();
            return;
        }

        // Causes locales : minuterie et interruption logicielle.
        const std::uint32_t vector =
            static_cast<std::uint32_t>(riscv64::LOCAL_VECTOR_BASE + cause);

        if (vector < VECTOR_COUNT) {
            if (Handler handler = g_handlers[vector]; handler != nullptr) {
                handler(BuildFrame(registers, vector));

                // Retour de cause locale (dont la minuterie) : point de bascule.
                aura::kernel::sched::OnInterruptReturn();
                return;
            }
        }

        // Sans gestionnaire, une cause locale se répéterait indéfiniment : on la
        // désarme plutôt que de laisser le cœur boucler.
        RISCV_CLEAR_CSR("sie", 1ull << cause);
        return;
    }

    // --- Exceptions synchrones ---
    const std::uint32_t vector =
        static_cast<std::uint32_t>(riscv64::EXCEPTION_VECTOR_BASE + cause);

    if (vector < VECTOR_COUNT) {
        if (Handler handler = g_handlers[vector]; handler != nullptr) {
            handler(BuildFrame(registers, vector));
            return;
        }
    }

    aura::kernel::PanicFrame(ExceptionName(cause), BuildFrame(registers, vector));
}