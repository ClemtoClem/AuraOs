#include "hal/display.hpp"

namespace HAL::Display {

bool IsSupported() {
    return false;
}

const char* Name() {
    return "aucun";
}

bool SetMode(std::uint32_t, std::uint32_t, std::uint32_t) {
    return false;
}

} // namespace HAL::Display
