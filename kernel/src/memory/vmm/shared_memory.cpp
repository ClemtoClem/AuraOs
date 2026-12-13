#include "memory/vmm/shared_memory.hpp"

#include "kernel/memory.hpp"
#include "memory/pma/arena.hpp"
#include "memory/vmm/page_table.hpp"

namespace aura::kernel::memory {

SharedMemory::SharedMemory(MemoryArena& arena, PhysicalPage* pages,
                           std::uint64_t capacity)
    : m_arena(&arena), m_pages(pages), m_capacity(capacity) {}

SharedMemory::~SharedMemory() {
    if (m_arena != nullptr) {
        for (std::uint64_t index = 0; index < m_count; ++index) {
            m_arena->ReleaseReference(m_pages[index]);
        }
    }
    if (m_pages != nullptr) {
        free(m_pages);
    }
}

MemoryResult<lib::Box<SharedMemory>> SharedMemory::Create(
    MemoryArena& arena, std::uint64_t pages) {
    if (pages == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (pages > static_cast<std::uint64_t>(~std::size_t{0}) / sizeof(PhysicalPage)) {
        return lib::Err(MemoryError::NoSpace);
    }

    auto* storage = static_cast<PhysicalPage*>(
        malloc(static_cast<std::size_t>(pages) * sizeof(PhysicalPage)));
    if (storage == nullptr) {
        return lib::Err(MemoryError::OutOfMemory);
    }

    auto object = lib::Box<SharedMemory>::TryMake(arena, storage, pages);
    if (object.IsNone()) {
        free(storage);
        return lib::Err(MemoryError::OutOfMemory);
    }

    for (std::uint64_t index = 0; index < pages; ++index) {
        const auto page = arena.AcquirePage();
        if (page.IsError()) {
            // `object` sort de portée : son destructeur rend les trames déjà
            // prises, puis le tableau. Aucun chemin ne fuit.
            return lib::Err(page.Error());
        }
        // Une trame recyclée peut contenir ce que son ancien propriétaire y a
        // laissé. Une mémoire partagée neuve doit être nulle.
        memset(DirectPointer<void>(page.Value().Address()), 0, Page::SIZE);
        object.Value()->m_pages[index] = page.Value();
        object.Value()->m_count        = index + 1;
    }

    return lib::Ok(std::move(object).Unwrap());
}

PhysicalPage SharedMemory::FrameAt(std::uint64_t index) const {
    KERNEL_REQUIRE(index < m_count, "SharedMemory : page hors bornes");
    return m_pages[index];
}

lib::Option<PhysicalPage> SharedMemory::PageAt(std::uint64_t offset) const {
    if (offset >= Bytes()) {
        return lib::NONE;
    }
    return lib::Some{m_pages[offset >> Page::SHIFT]};
}

} // namespace aura::kernel::memory
