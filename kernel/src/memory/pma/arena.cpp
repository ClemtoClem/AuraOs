#include "memory/pma/arena.hpp"

namespace aura::kernel::memory {

PhysicalMemoryArena::PhysicalMemoryArena(PhysicalMemoryManager& frames,
                                         const char* name, PhysicalZone zone)
    : m_frames(&frames), m_name(name != nullptr ? name : "dram"), m_zone(zone) {
    m_traits.access            = MediumAccess::ReadWrite;
    m_traits.executable        = true;
    m_traits.dma_capable       = true;
    m_traits.cache_coherent    = true;
    m_traits.allocatable       = true;
    m_traits.shareable         = true;
    m_traits.write_granularity = 1;
}

MemoryResult<PhysicalPage> PhysicalMemoryArena::AcquirePages(
    std::uint64_t count, const PhysicalAllocationConstraints& constraints) {
    PhysicalAllocationConstraints effective = constraints;
    effective.zone                         = m_zone;
    return m_frames->AllocatePages(count, effective);
}

void PhysicalMemoryArena::ReleasePages(PhysicalPage page, std::uint64_t count) {
    m_frames->FreePages(page, count);
}

void PhysicalMemoryArena::Acquire(PhysicalPage page) { m_frames->Acquire(page); }

void PhysicalMemoryArena::ReleaseReference(PhysicalPage page) {
    m_frames->ReleaseReference(page);
}

std::uint32_t PhysicalMemoryArena::References(PhysicalPage page) const {
    return m_frames->References(page);
}

std::uint64_t PhysicalMemoryArena::FreePageCount() const {
    return m_frames->FreePageCount();
}

std::uint64_t PhysicalMemoryArena::TotalPageCount() const {
    return m_frames->TotalPageCount();
}

} // namespace aura::kernel::memory
