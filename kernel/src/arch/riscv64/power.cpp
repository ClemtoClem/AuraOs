#include "hal/power.hpp"

#include <cstdint>

namespace HAL::Power {

namespace {

    /// SBI System Reset Extension (EID "SRST", FID 0).
    /// @param type 0 = arret, 1 = redemarrage a froid.
    [[nodiscard]] bool SystemReset(std::uint64_t type) {
        register std::uint64_t a0 asm("a0") = 0x5352'5354u;  // "SRST"
        register std::uint64_t a1 asm("a1") = 0;
        register std::uint64_t a2 asm("a2") = type;
        register std::uint64_t a3 asm("a3") = 0;
        asm volatile("ecall"
                     : "+r"(a0)
                     : "r"(a1), "r"(a2), "r"(a3)
                     : "memory");
        if (a0 == 0) {
            return true;
        }

        // Ancien appel SBI d'arret, pour les firmwares anterieurs a SRST.
        if (type == 0) {
            register std::uint64_t eid asm("a0") = 0x08;
            register std::uint64_t arg asm("a1") = 0;
            asm volatile("ecall" : "+r"(eid) : "r"(arg) : "memory");
        }
        return false;
    }

} /* namespace */

    bool Shutdown() {
        return SystemReset(0);
    }

    bool Restart() {
        return SystemReset(1);
    }

    const char* BackendName() {
        return "SBI SRST";
    }

} /* namespace HAL::Power */
