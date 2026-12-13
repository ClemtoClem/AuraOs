#include "memory/vmm/shared_memory_registry.hpp"

#include "memory/sync/lock_guard.hpp"
#include "memory/vmm/shared_memory.hpp"

namespace aura::kernel::memory {

namespace {

    constinit SharedMemoryRegistry g_shared_names;

} /* namespace */

MemoryStatus SharedMemoryRegistry::Register(lib::StringView name,
                                            SharedMemory& memory) {
    if (name.IsEmpty() || name.GetLength() > NAME_CAPACITY) {
        return lib::Err(MemoryError::InvalidArgument);
    }

    const LockGuard guard(m_lock);
    if (FindLocked(name) != nullptr) {
        return lib::Err(MemoryError::AlreadyMapped);
    }
    if (m_count >= CAPACITY) {
        return lib::Err(MemoryError::NoSpace);
    }

    Entry& entry = m_entries[m_count];
    for (std::size_t index = 0; index < name.GetLength(); ++index) {
        entry.name[index] = name[index];
    }
    entry.name[name.GetLength()] = '\0';
    entry.memory                 = &memory;
    ++m_count;
    return {};
}

SharedMemory* SharedMemoryRegistry::FindLocked(lib::StringView name) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (lib::StringView{m_entries[index].name} == name) {
            return m_entries[index].memory;
        }
    }
    return nullptr;
}

lib::Option<SharedMemory*> SharedMemoryRegistry::Find(lib::StringView name) {
    const LockGuard guard(m_lock);
    SharedMemory*   found = FindLocked(name);
    if (found == nullptr) {
        return lib::NONE;
    }
    return lib::Some{found};
}

lib::Option<const SharedMemory*> SharedMemoryRegistry::Find(
    lib::StringView name) const {
    const LockGuard guard(m_lock);
    for (std::size_t index = 0; index < m_count; ++index) {
        if (lib::StringView{m_entries[index].name} == name) {
            return lib::Some{static_cast<const SharedMemory*>(m_entries[index].memory)};
        }
    }
    return lib::NONE;
}

bool SharedMemoryRegistry::Remove(lib::StringView name) {
    const LockGuard guard(m_lock);

    for (std::size_t index = 0; index < m_count; ++index) {
        if (lib::StringView{m_entries[index].name} != name) {
            continue;
        }
        for (std::size_t next = index + 1; next < m_count; ++next) {
            m_entries[next - 1] = m_entries[next];
        }
        --m_count;
        m_entries[m_count] = Entry{};
        return true;
    }
    return false;
}

std::size_t SharedMemoryRegistry::Count() const {
    const LockGuard guard(m_lock);
    return m_count;
}

lib::Option<lib::StringView> SharedMemoryRegistry::NameAt(std::size_t index) const {
    const LockGuard guard(m_lock);
    if (index >= m_count) {
        return lib::NONE;
    }
    return lib::Some{lib::StringView{m_entries[index].name}};
}

SharedMemoryRegistry& SharedMemoryNames() {
    return g_shared_names;
}

} // namespace aura::kernel::memory
