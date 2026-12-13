#include "memory/sync/spinlock.hpp"

namespace aura::kernel::memory {

namespace {

    /// Nul tant qu'un seul coeur s'execute : il n'y a alors personne a servir.
    SpinHook g_hook = nullptr;

} /* namespace */

void SetSpinHook(SpinHook hook) {
    g_hook = hook;
}

void RunSpinHook() {
    if (g_hook != nullptr) {
        g_hook();
    }
}

} /* namespace aura::kernel::memory */
