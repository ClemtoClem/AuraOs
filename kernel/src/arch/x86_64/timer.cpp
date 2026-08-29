#include "hal/timer.hpp"

#include "hal/cpu.hpp"
#include "hal/interrupt.hpp"
#include "pit.hpp"

namespace HAL::Timer {

namespace {

    volatile std::uint64_t g_ticks     = 0;
    std::uint32_t          g_frequency = 0;
    TickHandler            g_handler   = nullptr;

    void OnTick(const Interrupt::Frame&) {
        g_ticks = g_ticks + 1;

        if (TickHandler handler = g_handler; handler != nullptr) {
            handler(g_ticks);
        }
    }

} /* namespace */

bool Init(std::uint32_t frequency_hz) {
    const std::uint32_t effective = x86_64::PIT::Init(frequency_hz);
    if (effective == 0) {
        return false;
    }

    g_frequency = effective;
    g_ticks     = 0;

    if (!Interrupt::Register(Interrupt::ToVector(Interrupt::IRQ_TIMER), OnTick)) {
        return false;
    }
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
        // Sans source de temps active, attendre serait un blocage définitif.
        return;
    }

    const std::uint64_t target = g_ticks + (milliseconds * g_frequency + 999) / 1000;
    while (g_ticks < target) {
        CPU::Halt();
    }
}

} /* namespace HAL::Timer */
