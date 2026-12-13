#include "memory/pma/bootstrap.hpp"

#include "kernel/memory.hpp"
#include "lib/contract.hpp"
#include "memory/pma/memory_map.hpp"

namespace aura::kernel::memory {

namespace {

    /// Instance globale, nulle en .bss faute de constructeur a executer.
    BootstrapAllocator g_bootstrap;

} /* namespace */

PhysicalRange LargestFreeRange(const HAL::BootInfo& info) {
    const ObstacleSet obstacles = ObstacleSet::FromBootInfo(info);

    PhysicalRange best{};
    ForEachUsableRegion(info, [&](PhysicalRange usable) {
        obstacles.ForEachGap(usable, [&](PhysicalRange gap) {
            if (gap.Length() > best.Length()) {
                best = gap;
            }
        });
    });

    return best;
}

MemoryStatus BootstrapAllocator::Initialise(PhysicalRange arena) {
    if (m_active) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (arena.IsEmpty()) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (!arena.IsAlignedTo(Page::SIZE)) {
        return lib::Err(MemoryError::InvalidAlignment);
    }

    m_arena  = arena;
    m_cursor = arena.Start();
    m_active = true;
    return {};
}

MemoryStatus BootstrapAllocator::InitialiseFrom(const HAL::BootInfo& info) {
    const PhysicalRange arena = LargestFreeRange(info);
    if (arena.IsEmpty()) {
        // Aucune plage libre : la carte memoire est inexploitable, et rien de ce
        // qui suit dans la sequence de demarrage ne pourra aboutir.
        return lib::Err(MemoryError::OutOfMemory);
    }
    return Initialise(arena);
}

MemoryResult<PhysicalAddress> BootstrapAllocator::Allocate(std::uint64_t bytes,
                                                           std::uint64_t alignment) {
    if (!m_active) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (bytes == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
        return lib::Err(MemoryError::InvalidAlignment);
    }

    const PhysicalAddress start = m_cursor.AlignUp(alignment);

    // Le test porte sur l'espace restant et non sur `start + bytes`, dont le
    // calcul pourrait deborder au sommet de l'espace d'adressage.
    if (start >= m_arena.End() || bytes > (m_arena.End() - start)) {
        return lib::Err(MemoryError::OutOfMemory);
    }

    m_cursor = start + bytes;

    // Remise a zero systematique : les tables de traduction et les bitmaps
    // exigent des octets nuls, et un appelant qui l'oublierait heriterait de ce
    // que le firmware a laisse.
    memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(start.Value())), 0, bytes);

    return lib::Ok(start);
}

MemoryResult<PhysicalPage> BootstrapAllocator::AllocatePages(std::uint64_t count) {
    if (count == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }

    const auto address = Allocate(count * Page::SIZE, Page::SIZE);
    if (address.IsError()) {
        return lib::Err(address.Error());
    }

    return lib::Ok(PhysicalPage::Containing(address.Value()));
}

PhysicalRange BootstrapAllocator::Remaining() const {
    if (!m_active) {
        return PhysicalRange{};
    }
    return PhysicalRange::FromBounds(m_cursor, m_arena.End()).AlignedInward(Page::SIZE);
}

std::uint64_t BootstrapAllocator::Used() const {
    return m_active ? (m_cursor - m_arena.Start()) : 0;
}

std::uint64_t BootstrapAllocator::Available() const {
    return m_active ? (m_arena.End() - m_cursor) : 0;
}

PhysicalRange BootstrapAllocator::Retire() {
    const PhysicalRange leftover = Remaining();
    m_active = false;
    return leftover;
}

BootstrapAllocator& Bootstrap() {
    return g_bootstrap;
}

} /* namespace aura::kernel::memory */
