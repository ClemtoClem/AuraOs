#include "hal/timer.hpp"

#include "cpu/topology.hpp"
#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"
#include "hpet.hpp"
#include "lapic.hpp"
#include "memory/sync/atomic.hpp"
#include "pit.hpp"

namespace HAL::Timer {

namespace {

    /**
     * @brief Compteur de battements de l'horloge murale.
     *
     * **Atomique, et non `volatile`.** Il est écrit par le cœur d'amorçage et lu
     * par les autres — la calibration du timer par cœur s'en sert comme étalon,
     * depuis un cœur secondaire. C'est donc un partage entre cœurs, et le noyau
     * a une règle pour cela : `memory::Atomic`.
     *
     * `volatile` ne dit rien de la cohérence entre processeurs. Il interdit au
     * compilateur de garder la valeur en registre, ce qui suffit à faire
     * terminer les boucles d'attente — c'est pourquoi cela fonctionnait — mais
     * c'est formellement une course, et surtout une exception silencieuse à la
     * discipline suivie partout ailleurs.
     *
     * L'ordre relâché suffit : rien ne dépend de ce compteur pour publier
     * d'autres écritures, et il se compile vers la même instruction qu'une
     * lecture ordinaire.
     */
    aura::kernel::memory::Atomic<std::uint64_t> g_ticks{0};
    std::uint32_t                         g_frequency = 0;
    TickHandler                           g_handler   = nullptr;

    /// Rappel de préemption, commun à tous les cœurs (voir la note du .hpp).
    LocalTickHandler g_local_handler = nullptr;

    // ========================================================================
    // Timer du Local APIC — la minuterie par cœur du x86_64
    // ========================================================================
    //
    // Le PIT 8254 est un périphérique unique de la carte mère, câblé sur l'IRQ 0
    // du PIC : seul le cœur d'amorçage le reçoit. Les cœurs secondaires n'ont
    // donc aucune source de temps tant qu'on ne leur donne pas celle qui, elle,
    // est bancarisée : le timer intégré au Local APIC de chaque cœur.
    //
    // Sa fréquence d'entrée — le bus du processeur divisé par la valeur du
    // registre de division — n'est écrite nulle part : il faut la mesurer. On la
    // mesure une fois, sur le PIT, au premier cœur qui en a besoin, puis chaque
    // cœur arme le sien avec le même décompte.
    //
    // Les décalages des registres vivent dans `lapic.hpp` : le timer intégré
    // n'est qu'une des fonctions du Local APIC, et une seule table de registres
    // vaut mieux que deux copies qui divergeront.
    using x86_64::LocalApic::REG_LVT_TIMER;
    using x86_64::LocalApic::REG_TIMER_CURRENT;
    using x86_64::LocalApic::REG_TIMER_DIVIDE;
    using x86_64::LocalApic::REG_TIMER_INITIAL;

    /// LVT Timer : bit 16 = masqué, bit 17 = mode périodique (rechargement auto).
    constexpr std::uint32_t APIC_LVT_MASKED   = 1u << 16;
    constexpr std::uint32_t APIC_LVT_PERIODIC = 1u << 17;

    /// Diviseur de la fréquence d'entrée : 0b0011 = division par 16.
    constexpr std::uint32_t APIC_DIVIDE_BY_16 = 0x3;

    /**
     * @brief Vecteur du timer de l'APIC.
     *
     * Au-dessus des lignes du PIC (32..47) et distinct de celui des IPI (0xF0) :
     * il ne passe pas par le PIC, et c'est le gestionnaire qui acquitte
     * lui-même auprès du Local APIC.
     */
    constexpr std::uint32_t APIC_TIMER_VECTOR = 0xFC;

    /// Fenêtre de mesure, en battements de l'horloge murale (donc en
    /// millisecondes à 1 kHz). Assez large pour lisser le bruit de mesure.
    constexpr std::uint64_t CALIBRATION_TICKS = 20;

    /**
     * @brief Décompte à charger dans le timer de l'APIC pour un battement.
     *
     * Mesuré une fois, réutilisé par tous les cœurs : la fréquence d'entrée du
     * timer est celle du bus, commune à toute la puce. Zéro tant que la mesure
     * n'a pas eu lieu.
     */
    aura::kernel::memory::Atomic<std::uint32_t> g_apic_count{0};

    /// @returns `true` si le cœur courant est celui qui a exécuté `Init`.
    [[nodiscard]] bool IsBootCpu() {
        return aura::kernel::Topology().Current().IsBootCpu();
    }

    /**
     * @brief Mesurer la vitesse du timer de l'APIC contre l'horloge murale.
     *
     * L'horloge murale du cœur d'amorçage — son PIT — bat déjà, et son compteur
     * `HAL::Timer::Ticks()` est visible de tous les cœurs. On s'en sert comme
     * étalon : on laisse le timer de l'APIC décompter pendant un nombre connu de
     * battements, et le chemin parcouru donne sa cadence. Aucun accès au canal 2
     * du PIT ni au bit de porte du haut-parleur, dont l'émulation est
     * capricieuse.
     *
     * @pre Le cœur d'amorçage a les interruptions ouvertes et son PIT armé — ce
     *      qui est le cas lorsqu'un cœur secondaire exécute ce code.
     * @returns Le nombre de battements du timer de l'APIC pendant un tick
     *          d'ordonnancement, ou 0 si la mesure a échoué.
     */
    [[nodiscard]] std::uint32_t CalibrateApicTimer(std::uint32_t frequency_hz) {
        if (!x86_64::LocalApic::IsMapped() || frequency_hz == 0) {
            return 0;
        }

        // Timer de l'APIC : masqué, one-shot, diviseur fixé.
        x86_64::LocalApic::Write(REG_TIMER_DIVIDE, APIC_DIVIDE_BY_16);
        x86_64::LocalApic::Write(REG_LVT_TIMER, APIC_LVT_MASKED);

        // Se caler sur un front de l'horloge murale avant de lancer le décompte.
        const std::uint64_t edge = Ticks();
        std::uint64_t       guard = 0;
        while (Ticks() == edge) {
            HAL::CPU::Relax();
            if (++guard > 50'000'000ull) {
                return 0; // L'horloge murale n'avance pas : mesure impossible.
            }
        }

        const std::uint64_t start = Ticks();
        x86_64::LocalApic::Write(REG_TIMER_INITIAL, 0xFFFF'FFFFu);

        // Bornée comme la précédente, et pour la même raison : ce code s'exécute
        // sur un cœur secondaire, et l'horloge qu'il interroge est tenue par un
        // *autre* cœur. Si celui-ci cessait de battre, le secondaire tournerait
        // ici indéfiniment — et le cœur d'amorçage, qui l'attend, finirait par
        // l'abandonner sans jamais savoir pourquoi.
        guard = 0;
        while (Ticks() - start < CALIBRATION_TICKS) {
            HAL::CPU::Relax();
            if (++guard > 50'000'000ull) {
                return 0;
            }
        }

        const std::uint32_t remaining = x86_64::LocalApic::Read(REG_TIMER_CURRENT);
        x86_64::LocalApic::Write(REG_LVT_TIMER, APIC_LVT_MASKED); // Timer arrêté.

        // **Le décompte a-t-il tenu la fenêtre ?**
        //
        // Le timer est en mode un coup : arrivé à zéro, il s'arrête et y reste.
        // Si la fenêtre de mesure a duré plus longtemps que le décompte, on lit
        // donc zéro — et l'on en déduirait que le timer a parcouru la totalité de
        // ses quatre milliards de pas, soit une cadence absurdement haute.
        //
        // Le résultat serait un décompte de rechargement énorme : le timer de
        // chaque cœur secondaire serait armé pour des dizaines de secondes, et
        // la préemption y disparaîtrait. Sans erreur, sans message — le noyau
        // aurait simplement l'air lent.
        //
        // À 62,5 MHz et vingt millisecondes, la marge est d'un facteur trois
        // mille. Elle fond dès que le timer bat plus vite ou la fenêtre s'allonge.
        if (remaining == 0) {
            return 0;
        }

        const std::uint32_t elapsed = 0xFFFF'FFFFu - remaining;

        // `elapsed` couvre CALIBRATION_TICKS battements de l'horloge murale, qui
        // bat à `frequency_hz`. Le tick d'ordonnancement bat à la même cadence :
        // le décompte d'un tick est donc `elapsed / CALIBRATION_TICKS`.
        // Zéro est rendu tel quel, et l'appelant le refuse : écrire zéro dans le
        // registre de rechargement **arrête** le compteur au lieu de l'armer.
        return static_cast<std::uint32_t>(elapsed / CALIBRATION_TICKS);
    }

    /// Armer le timer de l'APIC du cœur courant en mode périodique.
    void ArmApicPeriodic(std::uint32_t count) {
        x86_64::LocalApic::Write(REG_TIMER_DIVIDE, APIC_DIVIDE_BY_16);
        x86_64::LocalApic::Write(REG_LVT_TIMER, APIC_TIMER_VECTOR | APIC_LVT_PERIODIC);
        x86_64::LocalApic::Write(REG_TIMER_INITIAL, count);
    }

    /**
     * @brief Tick du timer de l'APIC : les cœurs secondaires.
     *
     * Il n'entretient pas l'horloge murale — c'est l'affaire du cœur d'amorçage
     * et de son PIT — mais il alimente l'ordonnanceur local, et acquitte
     * l'interruption auprès du Local APIC, ce vecteur ne passant pas par le PIC.
     */
    void OnTickApic(const Interrupt::Frame&) {
        if (LocalTickHandler local = g_local_handler; local != nullptr) {
            local();
        }

        x86_64::LocalApic::EndOfInterrupt();
    }

    /**
     * @brief Tick du PIT : le cœur d'amorçage.
     *
     * Il tient l'horloge murale et alimente aussi son propre ordonnanceur. Le
     * PIC est acquitté par le répartiteur, ce vecteur étant une ligne matérielle.
     */
    void OnTickPit(const Interrupt::Frame&) {
        g_ticks.FetchAdd(1, aura::kernel::memory::MemoryOrder::Relaxed);

        if (TickHandler handler = g_handler; handler != nullptr) {
            handler(g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed));
        }
        if (LocalTickHandler local = g_local_handler; local != nullptr) {
            local();
        }
    }

} /* namespace */

bool Init(std::uint32_t frequency_hz) {
    const std::uint32_t effective = x86_64::PIT::Init(frequency_hz);
    if (effective == 0) {
        return false;
    }

    g_frequency = effective;
    g_ticks.Store(0, aura::kernel::memory::MemoryOrder::Relaxed);

    // Le cœur d'amorçage sur le PIT (IRQ 0)...
    if (!Interrupt::Register(Interrupt::ToVector(Interrupt::IRQ_TIMER), OnTickPit)) {
        return false;
    }
    Interrupt::Unmask(Interrupt::IRQ_TIMER);

    // Le compteur haute résolution, si la machine en a un. Son absence n'est pas
    // une erreur : l'horloge monotone se rabat alors sur le compteur de
    // battements, mille fois plus grossier mais toujours monotone.
    (void)x86_64::Hpet::Init();

    // ...et le vecteur que les cœurs secondaires réclameront pour le timer de
    // leur APIC. La table des gestionnaires est commune : l'enregistrer ici
    // suffit pour tous.
    if (!Interrupt::Register(APIC_TIMER_VECTOR, OnTickApic)) {
        return false;
    }

    return true;
}

bool InitLocal(void) {
    if (g_frequency == 0) {
        return false; // `Init` n'a pas établi la base de temps.
    }
    // Le cœur d'amorçage est déjà servi par le PIT : rien à armer pour lui.
    if (IsBootCpu()) {
        return true;
    }

    if (!x86_64::LocalApic::IsMapped()) {
        return false; // Le réveil multi-cœur n'a pas projeté l'APIC.
    }
    // Première mesure, réutilisée ensuite. Les cœurs démarrant un à un, le
    // premier calibre seul, sans concurrence sur le canal 2 du PIT.
    std::uint32_t count = g_apic_count.Load(aura::kernel::memory::MemoryOrder::Acquire);
    if (count == 0) {
        count = CalibrateApicTimer(g_frequency);
        if (count == 0) {
            return false;
        }
        g_apic_count.Store(count, aura::kernel::memory::MemoryOrder::Release);
    }

    ArmApicPeriodic(count);
    return true;
}

void SetHandler(TickHandler handler) {
    const CPU::InterruptGuard guard;
    g_handler = handler;
}

void SetLocalHandler(LocalTickHandler handler) {
    const CPU::InterruptGuard guard;
    g_local_handler = handler;
}

std::uint64_t Ticks(void) {
    return g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed);
}

std::uint32_t Frequency(void) {
    return g_frequency;
}

std::uint64_t Counter(void) {
    // Le HPET quand il existe ; sinon le compteur de battements, qui a le mérite
    // d'être monotone lui aussi — seulement mille fois plus grossier.
    return x86_64::Hpet::IsAvailable() ? x86_64::Hpet::Counter() : g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed);
}

std::uint64_t CounterFrequency(void) {
    return x86_64::Hpet::IsAvailable() ? x86_64::Hpet::Frequency() : g_frequency;
}

std::uint64_t UptimeMs(void) {
    if (g_frequency == 0) {
        return 0;
    }
    return (g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed) * 1000ull) / g_frequency;
}

void SleepMs(std::uint64_t milliseconds) {
    if (g_frequency == 0 || !CPU::AreInterruptsEnabled()) {
        // Sans source de temps active, attendre serait un blocage définitif.
        return;
    }

    const std::uint64_t target = g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed) + (milliseconds * g_frequency + 999) / 1000;
    while (g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed) < target) {
        CPU::Halt();
    }
}

} /* namespace HAL::Timer */