#include "hal/timer.hpp"

#include "arch/riscv64/arch_registers.hpp"
#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"
#include "platform.hpp"
#include "sbi.hpp"

namespace HAL::Timer {

namespace {

    volatile std::uint64_t g_ticks     = 0;
    std::uint32_t          g_frequency = 0;
    TickHandler            g_handler   = nullptr;

    /// Nombre de battements du compteur `time` entre deux ticks.
    std::uint64_t g_interval = 0;
    /// Valeur du compteur visée par le prochain tick.
    std::uint64_t g_deadline = 0;

    /**
     * @brief Réarmer la minuterie pour le tick suivant.
     *
     * Le comparateur de la minuterie (mtimecmp) n'est accessible qu'en mode
     * machine : le mode superviseur passe donc obligatoirement par le firmware.
     * L'échéance est calculée à partir de la précédente et non de l'instant
     * courant, sans quoi le temps passé dans le gestionnaire ferait dériver la
     * cadence à chaque tick.
     */
    void ScheduleNextTick() {
        g_deadline += g_interval;
        riscv64::SBI::SetTimer(g_deadline);
    }

    void OnTick(const Interrupt::Frame&) {
        g_ticks = g_ticks + 1;

        // Réarmer efface du même coup le bit STIP en attente : c'est la seule
        // façon d'acquitter une interruption de minuterie sur RISC-V.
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

    // La cadence du compteur `time` est déclarée par le Device Tree
    // (/cpus/timebase-frequency) et recueillie pendant HAL::EarlyInit.
    const std::uint64_t counter_frequency = riscv64::TimebaseFrequency();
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

    g_deadline = RISCV_READ_CSR("time");
    ScheduleNextTick();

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
