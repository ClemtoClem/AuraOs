#include "hal/timer.hpp"

#include "arch/aarch64/arch_registers.hpp"
#include "gic.hpp"
#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"

namespace HAL::Timer {

namespace {

    volatile std::uint64_t g_ticks     = 0;
    std::uint32_t          g_frequency = 0;
    TickHandler            g_handler   = nullptr;

    /// Nombre de battements du compteur système entre deux ticks.
    std::uint64_t g_interval = 0;
    /// Valeur du compteur visée par le prochain tick.
    std::uint64_t g_deadline = 0;

    /**
     * @brief Réarmer le comparateur pour le tick suivant.
     *
     * Le Generic Timer est un compteur libre associé à un comparateur : il ne se
     * recharge pas seul, chaque interruption doit repositionner l'échéance.
     * L'échéance est calculée à partir de la précédente et non de l'instant
     * courant, sans quoi le temps passé dans le gestionnaire ferait dériver la
     * cadence à chaque tick.
     */
    void ScheduleNextTick() {
        g_deadline += g_interval;
        AARCH64_WRITE_SYSREG("cntv_cval_el0", g_deadline);
    }

    void OnTick(const Interrupt::Frame&) {
        g_ticks = g_ticks + 1;
        ScheduleNextTick();

        if (TickHandler handler = g_handler; handler != nullptr) {
            handler(g_ticks);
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
    g_ticks     = 0;

    const std::uint32_t vector = Interrupt::ToVector(Interrupt::IRQ_TIMER);
    if (!Interrupt::Register(vector, OnTick)) {
        return false;
    }

    // Priorité haute : l'ordonnancement préemptif dépend de ce tick.
    aarch64::GIC::SetPriority(vector, 0x00);

    g_deadline = AARCH64_READ_SYSREG("cntvct_el0");
    ScheduleNextTick();
    // CNTV_CTL_EL0.ENABLE = 1, IMASK = 0 : comparateur actif, interruption non masquée.
    AARCH64_WRITE_SYSREG("cntv_ctl_el0", 1);

    Interrupt::Unmask(Interrupt::IRQ_TIMER);
    return true;
}

void SetHandler(TickHandler handler) {
    const CPU::InterruptGuard guard;
    g_handler = handler;
}

std::uint64_t Ticks(void) {
    return g_ticks;
}

std::uint32_t Frequency(void) {
    return g_frequency;
}

std::uint64_t UptimeMs(void) {
    if (g_frequency == 0) {
        return 0;
    }
    return (g_ticks * 1000ull) / g_frequency;
}

void SleepMs(std::uint64_t milliseconds) {
    if (g_frequency == 0 || !CPU::AreInterruptsEnabled()) {
        return;
    }

    const std::uint64_t target = g_ticks + (milliseconds * g_frequency + 999) / 1000;
    while (g_ticks < target) {
        CPU::Halt();
    }
}

} /* namespace HAL::Timer */
