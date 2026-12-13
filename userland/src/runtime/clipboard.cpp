#include "runtime/clipboard.hpp"

namespace aura::runtime {

namespace {
    constinit Clipboard g_clipboard{};
}

Clipboard& Clipboard::Shared() {
    return g_clipboard;
}

void Clipboard::Set(aura::kernel::lib::StringView text) {
    m_text.Assign(text);
}

} /* namespace aura::runtime */
