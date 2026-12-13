#include "hal/interrupt.hpp"

#include "acpi.hpp"
#include "arch/x86_64/arch_registers.hpp"
#include "hal/cpu.hpp"
#include "idt.hpp"
#include "ioapic.hpp"
#include "kernel/panic.hpp"
#include "lapic.hpp"
#include "pic.hpp"
#include "sched/preempt.hpp"
#include "cpu/statistics.hpp"

namespace HAL::Interrupt {

namespace {

    Handler g_handlers[VECTOR_COUNT] = {};

    /**
     * @brief Qui route les interruptions de périphériques.
     *
     * Faux tant que `InitRouting` n'a pas réussi : le PIC 8259A tient alors le
     * rôle, comme au tout premier instant du démarrage. Vrai ensuite, et le PIC
     * est définitivement masqué.
     *
     * Le drapeau conditionne trois choses qui doivent changer **ensemble** : le
     * masquage d'une ligne, son acquittement, et la détection des interruptions
     * fantômes. Acquitter le PIC alors que l'IO-APIC route laisserait le Local
     * APIC croire l'interruption toujours en service, et plus rien de priorité
     * égale ou moindre ne serait délivré.
     */
    bool g_ioapic_routing = false;

    /**
     * @brief Cœur destinataire des interruptions de périphériques.
     *
     * Le cœur d'amorçage, et lui seul, pour l'instant : l'IO-APIC sait viser
     * n'importe lequel, mais répartir les lignes suppose de savoir laquelle
     * charge quel cœur — c'est l'affaire de l'équilibrage, pas du routage.
     */
    std::uint32_t g_irq_destination = 0;

    /// Libellés des 32 exceptions architecturales, pour les messages de panique.
    const char* const EXCEPTION_NAMES[32] = {
        "#DE Division par zéro",
        "#DB Debug",
        "NMI Interruption non masquable",
        "#BP Point d'arrêt",
        "#OF Dépassement",
        "#BR Borne dépassée",
        "#UD Opcode invalide",
        "#NM Coprocesseur indisponible",
        "#DF Double faute",
        "Dépassement de segment du coprocesseur",
        "#TS Segment de tâche invalide",
        "#NP Segment absent",
        "#SS Faute de pile",
        "#GP Faute de protection générale",
        "#PF Faute de page",
        "Réservé",
        "#MF Erreur en virgule flottante x87",
        "#AC Vérification d'alignement",
        "#MC Vérification machine",
        "#XM Exception SIMD",
        "#VE Exception de virtualisation",
        "#CP Vérification du contrôle de flux",
        "Réservé", "Réservé", "Réservé", "Réservé", "Réservé", "Réservé",
        "#HV Injection hyperviseur",
        "#VC Communication VMM",
        "#SX Exception de sécurité",
        "Réservé",
    };

    /// Traduit le bloc de registres x86 en Frame portable pour les gestionnaires.
    Frame BuildFrame(x86_64::Registers* registers) {
        return Frame{
            .vector        = registers->vector,
            .error_code    = registers->error_code,
            .instruction   = registers->rip,
            .stack_pointer = registers->rsp,
            .flags         = registers->rflags,
            // CR2 n'a de sens que pour une faute de page, et doit être lu avant
            // qu'une seconde faute ne l'écrase.
            .fault_address = (registers->vector == 14) ? x86_64::ReadCr2() : 0,
            .registers     = registers,
        };
    }

} /* namespace */

bool Init(void) {
    // La table des gestionnaires est partagée par tous les cœurs : elle ne se
    // remet à zéro qu'une fois, depuis le cœur d'amorçage.
    for (auto& handler : g_handlers) {
        handler = nullptr;
    }

    if (!x86_64::IDT::Init()) {
        return false;
    }

    // Le PIC est un périphérique unique de la machine, non un registre de cœur.
    x86_64::PIC::Init();
    return true;
}

bool InitLocal(void) {
    // L'IDT est bâtie une fois, mais chaque cœur doit charger son registre
    // IDTR : celui d'un cœur fraîchement réveillé est nul.
    x86_64::IDT::Load();

    // Le bit d'activation du Local APIC est bancarisé : celui d'un cœur
    // fraîchement réveillé est à zéro, et il ne recevrait alors ni IPI, ni
    // minuterie locale, ni ligne routée par l'IO-APIC. Sans effet tant que la
    // projection n'existe pas — le cœur d'amorçage repassera par la seconde
    // phase.
    (void)x86_64::LocalApic::EnableLocal();
    return true;
}

bool InitRouting(void) {
    // 1. Les registres du Local APIC : c'est lui qui acquittera désormais.
    if (!x86_64::LocalApic::Map() || !x86_64::LocalApic::EnableLocal()) {
        return false;
    }

    // 2. Le routeur. Sans lui, rien à basculer : le PIC reste en poste.
    if (!x86_64::IoApic::Init()) {
        return false;
    }

    // 3. Le destinataire : le cœur qui exécute cet appel, soit celui d'amorçage.
    g_irq_destination = x86_64::LocalApic::CurrentId();

    // 4. Le PIC est mis hors circuit. Le laisser actif ferait délivrer chaque
    //    ligne deux fois — une par contrôleur — et l'un des deux acquittements
    //    manquerait toujours.
    x86_64::PIC::Disable();

    // Rien n'est routé ici : chaque ligne l'est au moment où un pilote la
    // démasque, et **seulement** celles-là.
    //
    // Router les seize lignes héritées d'avance paraissait plus simple, et
    // c'était faux : l'IRQ 0 de l'horloge est redirigée vers la ligne globale 2,
    // mais l'IRQ 2 — la cascade du PIC, qui n'a plus aucun sens ici — y tombe
    // aussi par identité. La seconde écriture écrasait la première, et l'horloge
    // délivrait le vecteur 34 au lieu de 32 : un vecteur sans gestionnaire, donc
    // ignoré en silence. Le noyau n'avait plus de tick, et rien ne le disait.
    g_ioapic_routing = true;
    return true;
}

const char* ControllerName(void) {
    return g_ioapic_routing ? "IO-APIC + Local APIC" : "PIC 8259A";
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
    if (g_ioapic_routing) {
        x86_64::IoApic::Mask(x86_64::Acpi::TranslateIrq(irq).gsi);
        return;
    }
    x86_64::PIC::Mask(static_cast<std::uint8_t>(irq));
}

void Unmask(std::uint32_t irq) {
    if (g_ioapic_routing) {
        // La redirection est posée ici, et pas avant : c'est la demande d'un
        // pilote qui désigne la ligne, et elle seule. Router d'avance toutes les
        // lignes héritées ferait s'écraser entre elles celles que le firmware a
        // redirigées — voir la note d'`InitRouting`.
        const auto routing = x86_64::Acpi::TranslateIrq(irq);

        if (!x86_64::IoApic::Route(routing.gsi,
                                   static_cast<std::uint8_t>(ToVector(irq)),
                                   g_irq_destination, routing.level,
                                   routing.active_low)) {
            return;
        }
        x86_64::IoApic::Unmask(routing.gsi);
        return;
    }
    x86_64::PIC::Unmask(static_cast<std::uint8_t>(irq));
}

void EndOfInterrupt(std::uint32_t irq) {
    if (g_ioapic_routing) {
        // L'IO-APIC ne s'acquitte pas : c'est le Local APIC du cœur qui a reçu
        // l'interruption qui tient le registre en service.
        x86_64::LocalApic::EndOfInterrupt();
        return;
    }
    x86_64::PIC::EndOfInterrupt(static_cast<std::uint8_t>(irq));
}

} /* namespace HAL::Interrupt */

extern "C" void x86_64_InterruptDispatch(x86_64::Registers* registers) {
    using namespace HAL::Interrupt;
    ::aura::kernel::cpu::NoteInterrupt();

    const auto vector = static_cast<std::uint32_t>(registers->vector);

    // --- Lignes matérielles (IRQ 0..15 remappées sur les vecteurs 32..47) ---
    const bool is_hardware_irq = vector >= x86_64::PIC::VECTOR_BASE &&
                                 vector <  x86_64::PIC::VECTOR_BASE + x86_64::PIC::IRQ_COUNT;

    if (is_hardware_irq) {
        const auto irq = static_cast<std::uint8_t>(vector - x86_64::PIC::VECTOR_BASE);

        // Une interruption fantôme ne correspond à aucun périphérique : la
        // traiter enverrait un EOI de trop et désynchroniserait le PIC. Sous
        // l'IO-APIC la question ne se pose plus : le Local APIC délivre ses
        // fantômes sur son propre vecteur (0xFF), qui n'exige aucun
        // acquittement et n'a donc pas de gestionnaire.
        if (!g_ioapic_routing && x86_64::PIC::IsSpurious(irq)) {
            return;
        }

        if (Handler handler = g_handlers[vector]; handler != nullptr) {
            const Frame frame = BuildFrame(registers);
            handler(frame);
        }

        EndOfInterrupt(irq);

        // Point de bascule : si un tick a demandé un réordonnancement, il a lieu
        // ici, la pile d'interruption prête à être déroulée.
        aura::kernel::sched::OnInterruptReturn();
        return;
    }

    // --- Exceptions et interruptions logicielles ---
    if (Handler handler = g_handlers[vector]; handler != nullptr) {
        const Frame frame = BuildFrame(registers);
        handler(frame);

        // Les vecteurs au-dessus des exceptions architecturales (IPI, timer de
        // l'APIC) sont eux aussi un point de bascule sûr.
        if (vector >= 32) {
            aura::kernel::sched::OnInterruptReturn();
        }
        return;
    }

    // Sans gestionnaire, une exception du processeur est fatale : continuer
    // rejouerait indéfiniment l'instruction fautive.
    if (vector < 32) {
        const Frame frame = BuildFrame(registers);
        aura::kernel::PanicFrame(EXCEPTION_NAMES[vector], frame);
    }

    // Une interruption logicielle non réclamée est simplement ignorée.
}