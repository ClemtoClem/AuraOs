#include "hal/power.hpp"

#include "acpi.hpp"

namespace HAL::Power {

    bool Shutdown() {
        return x86_64::Acpi::PowerOff();
    }

    bool Restart() {
        return x86_64::Acpi::Reset();
    }

    const char* BackendName() {
        return "ACPI";
    }

} /* namespace HAL::Power */
