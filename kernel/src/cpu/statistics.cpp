#include "cpu/statistics.hpp"

#include "cpu/topology.hpp"

namespace kernel::cpu {

void NoteInterrupt() {
    if (!Topology().IsInitialised()) {
        return;
    }
    ++Topology().Current().Statistics().interrupts;
}

void NoteContextSwitch() {
    if (!Topology().IsInitialised()) {
        return;
    }
    ++Topology().Current().Statistics().context_switch;
}

void NoteIdleTick() {
    if (!Topology().IsInitialised()) {
        return;
    }
    ++Topology().Current().Statistics().idle_ticks;
}

} /* namespace kernel::cpu */
