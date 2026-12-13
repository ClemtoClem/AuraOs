#include "runtime/shell_state.hpp"

#include <new>

#include "kernel/memory.hpp"

namespace aura::runtime {

namespace {

    constinit CommandHistory g_history{};
    constinit ShellSymbols g_symbols{};

    class Guard {
    public:
        explicit Guard(aura::kernel::memory::Spinlock& lock) : m_lock(lock) { m_lock.Lock(); }
        ~Guard() { m_lock.Unlock(); }
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;

    private:
        aura::kernel::memory::Spinlock& m_lock;
    };

} /* namespace */

// ============================================================================
// HISTORIQUE
// ============================================================================

CommandHistory& CommandHistory::Shared() { return g_history; }

bool CommandHistory::EnsureStorage() {
    if (m_entries != nullptr) return true;
    void* block = malloc(sizeof(aura::kernel::lib::String) * CAPACITY);
    if (block == nullptr) return false;
    auto* entries = static_cast<aura::kernel::lib::String*>(block);
    for (std::size_t index = 0; index < CAPACITY; ++index) {
        new (static_cast<void*>(entries + index)) aura::kernel::lib::String();
    }
    m_entries = entries;
    return true;
}

aura::kernel::lib::String& CommandHistory::Slot(std::size_t index) const {
    return m_entries[(m_head + index) % CAPACITY];
}

void CommandHistory::Add(aura::kernel::lib::StringView line) {
    // Les blancs de fin (retour a la ligne final) ne distinguent pas deux
    // commandes ; une commande vide n'a rien a rappeler.
    std::size_t length = line.Size();
    while (length > 0 && (line[length - 1] == ' ' || line[length - 1] == '\n' ||
                          line[length - 1] == '\t' || line[length - 1] == '\r')) {
        --length;
    }
    if (length == 0) return;
    if (length > MAX_ENTRY) length = MAX_ENTRY;
    const aura::kernel::lib::StringView kept = line.Sub(0, length);

    const Guard guard(m_lock);
    if (!EnsureStorage()) return;
    if (m_count != 0 && Slot(m_count - 1).View() == kept) return;
    if (m_count == CAPACITY) {
        // La plus ancienne cede sa place ; son tampon est reutilise.
        m_head = (m_head + 1) % CAPACITY;
        --m_count;
    }
    Slot(m_count) = kept;
    ++m_count;
    ++m_generation;
}

std::size_t CommandHistory::Count() const {
    const Guard guard(m_lock);
    return m_count;
}

bool CommandHistory::At(std::size_t index, aura::kernel::lib::String& line) const {
    const Guard guard(m_lock);
    if (index >= m_count) return false;
    line = Slot(index).View();
    return true;
}

bool CommandHistory::Remove(std::size_t index) {
    const Guard guard(m_lock);
    if (index >= m_count) return false;
    for (std::size_t position = index; position + 1 < m_count; ++position) {
        // Echange plutot que copie : aucune allocation sous le verrou.
        aura::kernel::lib::String moved = static_cast<aura::kernel::lib::String&&>(Slot(position + 1));
        Slot(position) = static_cast<aura::kernel::lib::String&&>(moved);
    }
    --m_count;
    Slot(m_count).Clear();
    ++m_generation;
    return true;
}

void CommandHistory::Clear() {
    const Guard guard(m_lock);
    for (std::size_t index = 0; index < m_count; ++index) Slot(index).Clear();
    m_head = 0;
    m_count = 0;
    ++m_generation;
}

std::uint32_t CommandHistory::Generation() const {
    const Guard guard(m_lock);
    return m_generation;
}

// ============================================================================
// NOMS DE LA SESSION
// ============================================================================

ShellSymbols& ShellSymbols::Shared() { return g_symbols; }

void ShellSymbols::Begin() { m_pending_count = 0; }

void ShellSymbols::Add(aura::kernel::lib::StringView name, SymbolKind kind) {
    // Liste en preparation : seul le service de shell l'ecrit, pas de verrou.
    if (m_pending_count >= CAPACITY || name.Empty() || name.Size() > NAME_LENGTH) return;
    for (std::size_t index = 0; index < m_pending_count; ++index) {
        if (aura::kernel::lib::StringView{m_pending[index].name} == name) return;
    }
    Entry& entry = m_pending[m_pending_count++];
    for (std::size_t index = 0; index < name.Size(); ++index) entry.name[index] = name[index];
    entry.name[name.Size()] = '\0';
    entry.kind = kind;
}

void ShellSymbols::Commit() {
    const Guard guard(m_lock);
    for (std::size_t index = 0; index < m_pending_count; ++index) {
        m_published[index] = m_pending[index];
    }
    m_published_count = m_pending_count;
}

void ShellSymbols::ForEach(void (*visit)(void*, aura::kernel::lib::StringView, SymbolKind),
                           void* context) const {
    if (visit == nullptr) return;
    const Guard guard(m_lock);
    for (std::size_t index = 0; index < m_published_count; ++index) {
        visit(context, aura::kernel::lib::StringView{m_published[index].name}, m_published[index].kind);
    }
}

void ShellSymbols::SetWorkingDirectory(aura::kernel::lib::StringView path) {
    const Guard guard(m_lock);
    std::size_t length = path.Size() < sizeof(m_cwd) - 1 ? path.Size() : sizeof(m_cwd) - 1;
    if (length == 0) {
        m_cwd[0] = '/';
        length = 1;
    } else {
        for (std::size_t index = 0; index < length; ++index) m_cwd[index] = path[index];
    }
    m_cwd[length] = '\0';
}

void ShellSymbols::WorkingDirectory(aura::kernel::lib::BasicText<256>& path) const {
    const Guard guard(m_lock);
    path.Assign(aura::kernel::lib::StringView{m_cwd});
    if (path.Empty()) path.Assign("/");
}

std::size_t ShellSymbols::Count() const {
    const Guard guard(m_lock);
    return m_published_count;
}

} /* namespace aura::runtime */
