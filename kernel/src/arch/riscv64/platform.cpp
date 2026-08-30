#include "platform.hpp"

namespace riscv64 {

namespace {

    std::uint64_t g_timebase_frequency = 0;

} /* namespace */

std::uint64_t TimebaseFrequency(void) {
    return g_timebase_frequency;
}

void SetTimebaseFrequency(std::uint64_t hertz) {
    g_timebase_frequency = hertz;
}

} /* namespace riscv64 */
