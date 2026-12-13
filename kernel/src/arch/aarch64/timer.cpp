#include "hal/timer.hpp"

#include "arch/aarch64/arch_registers.hpp"
#include "cpu/topology.hpp"
#include "gic.hpp"
#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"
#include "memory/sync/atomic.hpp"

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

    /**
     * @brief Rappel de préemption, commun à tous les cœurs.
     *
     * Posé une seule fois par le cœur d'amorçage, avant que le moindre cœur
     * secondaire ne démarre : les autres le lisent tel quel, la barrière du
     * réveil garantissant qu'ils voient sa valeur définitive.
     */
    LocalTickHandler g_local_handler = nullptr;

    /**
     * @brief Nombre de battements du compteur système entre deux ticks.
     *
     * Identique sur tous les cœurs — `CNTFRQ_EL0` est câblé par le firmware à la
     * même valeur partout — donc partagé sans risque.
     */
    std::uint64_t g_interval = 0;

    /**
     * @brief Vérifie si le cœur courant est celui qui a exécuté `Init`.
     * @return `true` si le cœur courant est le cœur d'amorçage, `false` sinon.
     */
    [[nodiscard]] bool IsBootCpu() {
        return aura::kernel::Topology().Current().IsBootCpu();
    }

    /**
     * @brief Réarmer le comparateur de **ce** cœur pour le battement suivant.
     *
     * `CNTV_CVAL_EL0` est bancarisé : chaque cœur voit le sien. Il retient la
     * dernière échéance écrite, ce qui en fait le support naturel du calcul —
     * aucun état partagé n'est nécessaire, et la nouvelle échéance se déduit de
     * la précédente et non de l'instant courant : le temps passé dans le
     * gestionnaire ne fait donc pas dériver la cadence.
     */
    void ScheduleNextTick() {
        const std::uint64_t next = AARCH64_READ_SYSREG("cntv_cval_el0") + g_interval;
        AARCH64_WRITE_SYSREG("cntv_cval_el0", next);
    }

    /**
     * @brief Armer la minuterie virtuelle du cœur courant.
     *
     * Les trois registres touchés — `CNTV_CVAL_EL0`, `CNTV_CTL_EL0` et, via le
     * GIC, l'autorisation du PPI 27 — sont propres au cœur. Un cœur fraîchement
     * réveillé les trouve au repos, quoi qu'ait fait le cœur d'amorçage.
     */
    void ArmLocalTimer() {
        const std::uint32_t vector = Interrupt::ToVector(Interrupt::IRQ_TIMER);

        // Première échéance : maintenant plus un intervalle.
        AARCH64_WRITE_SYSREG("cntv_cval_el0",
                             AARCH64_READ_SYSREG("cntvct_el0") + g_interval);

        // CNTV_CTL_EL0.ENABLE = 1, IMASK = 0 : comparateur actif, non masqué.
        AARCH64_WRITE_SYSREG("cntv_ctl_el0", 1);
        // Priorité haute : l'ordonnancement préemptif dépend de ce tick. La
        // priorité d'un PPI est, elle aussi, bancarisée.
        aarch64::GIC::SetPriority(vector, 0x00);
        Interrupt::Unmask(Interrupt::IRQ_TIMER);
    }

    /**
     * @brief Gestionnaire de l'interruption de la minuterie.
     * @param frame Contexte d'interruption.
     */
    void OnTick(const Interrupt::Frame&) {
        ScheduleNextTick();

        // L'horloge murale n'est tenue que par le cœur d'amorçage : la faire
        // avancer depuis chaque cœur la ferait courir N fois trop vite.
        if (IsBootCpu()) {
            g_ticks.FetchAdd(1, aura::kernel::memory::MemoryOrder::Relaxed);
            if (TickHandler handler = g_handler; handler != nullptr) {
                handler(g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed));
            }
        }

        // La préemption, elle, concerne chaque cœur : c'est le tick de sa propre
        // minuterie qui alimente son ordonnanceur.
        if (LocalTickHandler local = g_local_handler; local != nullptr) {
            local();
        }
    }

} /* namespace */

bool Init(std::uint32_t frequency_hz) {
    if (frequency_hz == 0) {
        return false;
    }

    // CNTFRQ_EL0 est programmé par le firmware et donne la cadence du compteur
    // système (62,5 MHz sur la machine `virt` de QEMU).
    const std::uint64_t counter_frequency = AARCH64_READ_SYSREG("cntfrq_el0");
    if (counter_frequency == 0 || frequency_hz > counter_frequency) {
        return false;
    }

    g_interval  = counter_frequency / frequency_hz;
    g_frequency = static_cast<std::uint32_t>(counter_frequency / g_interval);
    g_ticks.Store(0, aura::kernel::memory::MemoryOrder::Relaxed);

    const std::uint32_t vector = Interrupt::ToVector(Interrupt::IRQ_TIMER);
    if (!Interrupt::Register(vector, OnTick)) {
        return false;
    }

    ArmLocalTimer();
    return true;
}

bool InitLocal(void) {
    if (g_interval == 0) {
        // `Init` n'a pas encore établi la base de temps.
        return false;
    }

    ArmLocalTimer();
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
    // Le compteur système lui-même, celui-là même que le comparateur du tick
    // surveille. Libre, monotone, et bien plus fin que le battement.
    return AARCH64_READ_SYSREG("cntvct_el0");
}

std::uint64_t CounterFrequency(void) {
    // Programmée par le firmware, identique sur tous les cœurs.
    return AARCH64_READ_SYSREG("cntfrq_el0");
}

std::uint64_t UptimeMs(void) {
    if (g_frequency == 0) {
        return 0;
    }
    return (g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed) * 1000ull) / g_frequency;
}

void SleepMs(std::uint64_t milliseconds) {
    if (g_frequency == 0 || !CPU::AreInterruptsEnabled()) {
        return;
    }

    const std::uint64_t target = g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed) + (milliseconds * g_frequency + 999) / 1000;
    while (g_ticks.Load(aura::kernel::memory::MemoryOrder::Relaxed) < target) {
        CPU::Halt();
    }
}

} /* namespace HAL::Timer */