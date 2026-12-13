#include "input/input.hpp"

#include "arch/input.hpp"

namespace aura::kernel::input {

namespace {

    bool g_initialised = false;
    bool g_available = false;

    constexpr std::size_t MAX_POLLERS = 8;
    struct Poller {
        PollFn poll = nullptr;
        void* context = nullptr;
    };
    Poller g_pollers[MAX_POLLERS]{};
    std::uint8_t g_next_device = 1;  // 0 : le contrôleur PS/2

} /* namespace */

bool Initialise() {
    if (g_initialised) {
        return g_available;
    }
    g_initialised = true;
    g_available = arch::Input::Initialise();
    return g_available;
}

const char* DriverName() {
    return g_available ? arch::Input::Name() : "aucun";
}

bool Publish(const RawEvent& event) {
    RawEvent stamped = event;
    stamped.timestamp_ms = HAL::Timer::UptimeMs();
    return Events().Push(stamped);
}

bool RegisterPoller(PollFn poll, void* context) {
    for (Poller& slot : g_pollers) {
        if (slot.poll == nullptr) {
            slot.context = context;
            __atomic_store_n(&slot.poll, poll, __ATOMIC_RELEASE);
            return true;
        }
    }
    return false;
}

void UnregisterPoller(void* context) {
    for (Poller& slot : g_pollers) {
        if (slot.context == context) {
            __atomic_store_n(&slot.poll, static_cast<PollFn>(nullptr), __ATOMIC_RELEASE);
            slot.context = nullptr;
        }
    }
}

void PollDevices() {
    for (Poller& slot : g_pollers) {
        const PollFn poll = __atomic_load_n(&slot.poll, __ATOMIC_ACQUIRE);
        if (poll != nullptr) poll(slot.context);
    }
}

std::uint8_t NextDeviceNumber() {
    return __atomic_fetch_add(&g_next_device, 1, __ATOMIC_RELAXED);
}

} /* namespace aura::kernel::input */
