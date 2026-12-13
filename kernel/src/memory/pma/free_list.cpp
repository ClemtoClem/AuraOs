#include "memory/pma/free_list.hpp"

#include "memory/sync/lock_guard.hpp"

namespace aura::kernel::memory {

MemoryStatus FreeListAllocator::Initialise(PageMetadataTable& metadata) {
    if (m_metadata != nullptr) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (!metadata.IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }

    m_metadata = &metadata;
    m_head     = NO_FRAME;
    m_free     = 0;
    m_total    = 0;
    return {};
}

void FreeListAllocator::PushLocked(PhysicalPage page) {
    PageMetadata& entry = m_metadata->At(page);

    entry.next  = m_head;
    entry.prev  = NO_FRAME;
    entry.order = 0;
    entry.flags = static_cast<std::uint16_t>(PageFlag::Free);
    entry.references.Store(0, MemoryOrder::Relaxed);

    m_head = static_cast<std::uint32_t>(page.Index());
    ++m_free;
}

MemoryStatus FreeListAllocator::Release(PhysicalRange range) {
    const LockGuard guard(m_lock);

    if (!IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }

    const PhysicalRange usable = range.AlignedInward(Page::SIZE);
    if (usable.IsEmpty()) {
        return lib::Err(MemoryError::InvalidRange);
    }

    const std::uint64_t count = usable.PageCount();
    for (std::uint64_t offset = 0; offset < count; ++offset) {
        const PhysicalPage page = PhysicalPage::Containing(usable.Start()) + offset;
        if (!m_metadata->Covers(page)) {
            return lib::Err(MemoryError::InvalidAddress);
        }
        PushLocked(page);
        ++m_total;
    }

    return {};
}

MemoryResult<PhysicalPage> FreeListAllocator::AllocatePage() {
    const LockGuard guard(m_lock);

    if (!IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (m_head == NO_FRAME) {
        return lib::Err(MemoryError::OutOfMemory);
    }

    const PhysicalPage page{m_head};
    PageMetadata&      entry = m_metadata->At(page);

    m_head = entry.next;

    entry.next  = NO_FRAME;
    entry.prev  = NO_FRAME;
    entry.flags = 0;
    entry.references.Store(1, MemoryOrder::Relaxed);
    --m_free;

    return lib::Ok(page);
}

MemoryResult<PhysicalPage> FreeListAllocator::AllocatePages(std::uint64_t count) {
    if (count == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (count > 1) {
        // Voir la note de l'en-tete : la contiguite n'est pas representable ici.
        return lib::Err(MemoryError::NoSpace);
    }
    return AllocatePage();
}

MemoryResult<PhysicalPage> FreeListAllocator::AllocateOrder(Order order) {
    if (order != 0) {
        return lib::Err(MemoryError::NoSpace);
    }
    return AllocatePage();
}

void FreeListAllocator::FreePage(PhysicalPage page) {
    const LockGuard guard(m_lock);

    KERNEL_REQUIRE(IsReady(), "FreeListAllocator : liberation avant initialisation");
    KERNEL_REQUIRE(m_metadata->Covers(page),
                   "FreeListAllocator : trame hors de la table de metadonnees");

    // Sans ce controle, la trame se retrouverait deux fois dans la liste et
    // serait distribuee a deux appelants — la pire panne possible ici, car elle
    // ne se manifeste que bien plus tard, sous forme de corruption.
    KERNEL_REQUIRE(!m_metadata->HasFlag(page, PageFlag::Free),
                   "FreeListAllocator : double liberation");

    PushLocked(page);
}

void FreeListAllocator::FreePages(PhysicalPage page, std::uint64_t count) {
    for (std::uint64_t offset = 0; offset < count; ++offset) {
        FreePage(page + offset);
    }
}

void FreeListAllocator::FreeOrder(PhysicalPage page, Order order) {
    FreePages(page, PagesInOrder(order));
}

} /* namespace aura::kernel::memory */
