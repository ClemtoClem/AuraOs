#include "runtime/input_state.hpp"

namespace aura::runtime {

namespace {

    constinit InputState g_input{};

} /* namespace */

InputState& SharedInput() {
    return g_input;
}

} /* namespace aura::runtime */
