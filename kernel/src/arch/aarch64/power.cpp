#include "hal/power.hpp"

#include <cstdint>

namespace HAL::Power {

namespace {

    /// Appel PSCI 64 bits sans argument. SYSTEM_OFF et SYSTEM_RESET ne
    /// reviennent pas lorsque le firmware les accepte ; un retour signale donc
    /// un echec ou une absence de conduit HVC.
    [[nodiscard]] bool PsciCall(std::uint64_t function) {
        register std::uint64_t x0 asm("x0") = function;
        asm volatile("hvc #0" : "+r"(x0) : : "memory");
        return x0 == 0;
    }

} /* namespace */

    bool Shutdown() {
        return PsciCall(0x8400'0008u);  // PSCI SYSTEM_OFF
    }

    bool Restart() {
        return PsciCall(0x8400'0009u);  // PSCI SYSTEM_RESET
    }

    const char* BackendName() {
        return "PSCI";
    }

} /* namespace HAL::Power */
