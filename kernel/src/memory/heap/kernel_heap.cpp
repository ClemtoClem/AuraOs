#include "memory/heap/kernel_heap.hpp"

namespace aura::kernel::memory {

namespace {

    PhysicalPageSource g_source;
    SystemHeap         g_heap;
    bool               g_ready = false;

} /* namespace */

MemoryStatus InitialiseHeap(PhysicalMemoryManager& frames) {
    if (g_ready) {
        return lib::Err(MemoryError::InvalidState);
    }

    g_source.Bind(frames);

    const auto status = g_heap.Initialise(g_source);
    if (status.IsError()) {
        return status;
    }

    g_ready = true;
    return {};
}

SystemHeap& Heap() {
    return g_heap;
}

bool IsHeapReady() {
    return g_ready;
}

} /* namespace aura::kernel::memory */
