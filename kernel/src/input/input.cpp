#include "input/input.hpp"

#include "arch/input.hpp"

namespace kernel::input {

namespace {

    bool g_initialised = false;
    bool g_available = false;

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

bool Publish(const Event& event) {
    Event stamped = event;
    stamped.timestamp_ms = HAL::Timer::UptimeMs();
    return Events().Push(stamped);
}

} /* namespace kernel::input */
