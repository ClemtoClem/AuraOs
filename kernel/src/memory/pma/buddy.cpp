#include "memory/pma/buddy.hpp"

#include <bit>

#include "memory/sync/lock_guard.hpp"

namespace aura::kernel::memory {

namespace {

    /// Compagnon d'un bloc : le voisin avec lequel il peut fusionner.
    ///
    /// Le OU exclusif fonctionne parce qu'un bloc d'ordre n est toujours aligne
    /// sur 2^n trames : son numero a donc ses n bits de poids faible nuls, et
    /// basculer le bit n donne l'autre moitie du bloc d'ordre n+1.
    [[nodiscard]] constexpr std::uint64_t BuddyFrame(std::uint64_t frame, Order order) {
        return frame ^ (std::uint64_t{1} << order);
    }

    /// Premiere trame du bloc d'ordre n+1 formé par un bloc et son compagnon.
    [[nodiscard]] constexpr std::uint64_t ParentFrame(std::uint64_t frame, Order order) {
        return frame & ~(std::uint64_t{1} << order);
    }

} /* namespace */

MemoryStatus BuddyAllocator::Initialise(PageMetadataTable& metadata) {
    if (m_metadata != nullptr) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (!metadata.IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }

    m_metadata = &metadata;
    for (std::uint64_t order = 0; order < ORDER_COUNT; ++order) {
        m_heads[order]  = NO_FRAME;
        m_blocks[order] = 0;
    }
    m_free  = 0;
    m_total = 0;
    return {};
}

void BuddyAllocator::PushLocked(PhysicalPage page, Order order) {
    PageMetadata& entry = m_metadata->At(page);

    entry.prev  = NO_FRAME;
    entry.next  = m_heads[order];
    entry.order = static_cast<std::uint8_t>(order);
    entry.flags = static_cast<std::uint16_t>(PageFlag::Free | PageFlag::Head);
    entry.references.Store(0, MemoryOrder::Relaxed);

    if (m_heads[order] != NO_FRAME) {
        m_metadata->At(PhysicalPage{m_heads[order]}).prev =
            static_cast<std::uint32_t>(page.Index());
    }

    m_heads[order] = static_cast<std::uint32_t>(page.Index());
    ++m_blocks[order];
}

void BuddyAllocator::RemoveLocked(PhysicalPage page, Order order) {
    PageMetadata& entry = m_metadata->At(page);

    // Le chainage double n'existe que pour cette operation : retirer un
    // compagnon situe au milieu d'une liste. Une liste simple obligerait à la
    // parcourir, ce qui ruinerait le temps constant de la fusion.
    if (entry.prev != NO_FRAME) {
        m_metadata->At(PhysicalPage{entry.prev}).next = entry.next;
    } else {
        m_heads[order] = entry.next;
    }

    if (entry.next != NO_FRAME) {
        m_metadata->At(PhysicalPage{entry.next}).prev = entry.prev;
    }

    entry.next  = NO_FRAME;
    entry.prev  = NO_FRAME;
    entry.flags = 0;
    --m_blocks[order];
}

PhysicalPage BuddyAllocator::PopLocked(Order order) {
    const PhysicalPage page{m_heads[order]};
    RemoveLocked(page, order);
    return page;
}

bool BuddyAllocator::IsBuddyMergeable(PhysicalPage buddy, Order order) const {
    // Trois conditions, toutes indispensables :
    //   - le compagnon doit exister dans la table, sinon il sort de la memoire
    //     geree et la fusion depasserait la plage ;
    //   - il doit etre libre ;
    //   - il doit etre de *meme ordre*, sinon il est deja engage dans un bloc
    //     plus grand ou coupe en morceaux plus petits.
    if (!m_metadata->Covers(buddy)) {
        return false;
    }

    const PageMetadata& entry = m_metadata->At(buddy);
    if (!Has(static_cast<PageFlag>(entry.flags), PageFlag::Free)) {
        return false;
    }
    if (!Has(static_cast<PageFlag>(entry.flags), PageFlag::Head)) {
        return false;
    }
    return entry.order == order;
}

MemoryStatus BuddyAllocator::Release(PhysicalRange range) {
    const LockGuard guard(m_lock);

    if (!IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }

    const PhysicalRange usable = range.AlignedInward(Page::SIZE);
    if (usable.IsEmpty()) {
        return lib::Err(MemoryError::InvalidRange);
    }

    std::uint64_t       frame     = usable.Start().Value() >> Page::SHIFT;
    const std::uint64_t last      = usable.End().Value() >> Page::SHIFT;

    while (frame < last) {
        if (!m_metadata->Covers(PhysicalPage{frame})) {
            return lib::Err(MemoryError::InvalidAddress);
        }

        // Plus grand ordre compatible à la fois avec l'alignement de la trame
        // courante et avec ce qui reste de la plage. L'alignement seul ne
        // suffit pas : un bloc trop grand deborderait.
        Order order = 0;
        while (order < MAX_ORDER) {
            const std::uint64_t next = order + 1;
            const std::uint64_t size = std::uint64_t{1} << next;
            if ((frame & (size - 1)) != 0 || frame + size > last) {
                break;
            }
            order = static_cast<Order>(next);
        }

        PushLocked(PhysicalPage{frame}, order);

        const std::uint64_t size = PagesInOrder(order);
        m_free  += size;
        m_total += size;
        frame   += size;
    }

    return {};
}

MemoryResult<PhysicalPage> BuddyAllocator::AllocateOrder(Order order) {
    const LockGuard guard(m_lock);

    if (!IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (order > MAX_ORDER) {
        return lib::Err(MemoryError::UnsupportedPageSize);
    }

    // Chercher le plus petit bloc capable de satisfaire la demande.
    Order available = order;
    while (available <= MAX_ORDER && m_heads[available] == NO_FRAME) {
        ++available;
    }

    if (available > MAX_ORDER) {
        // La distinction porte du sens pour l'appelant : s'il reste assez de
        // trames mais aucun bloc assez grand, c'est de la fragmentation, et
        // reessayer avec un ordre plus petit peut reussir.
        return lib::Err(m_free >= PagesInOrder(order) ? MemoryError::NoSpace
                                                      : MemoryError::OutOfMemory);
    }

    PhysicalPage block = PopLocked(available);

    // Redescendre jusqu'a l'ordre demande, en remettant chaque moitie haute en
    // circulation. Le bloc conserve est toujours la moitie basse, ce qui
    // preserve son alignement.
    while (available > order) {
        --available;
        const PhysicalPage upper = block + PagesInOrder(available);
        PushLocked(upper, available);
    }

    PageMetadata& entry = m_metadata->At(block);
    entry.order = static_cast<std::uint8_t>(order);
    entry.flags = static_cast<std::uint16_t>(PageFlag::Head);
    entry.references.Store(1, MemoryOrder::Relaxed);

    m_free -= PagesInOrder(order);
    return lib::Ok(block);
}

MemoryResult<PhysicalPage> BuddyAllocator::AllocatePage() {
    return AllocateOrder(0);
}

MemoryResult<PhysicalPage> BuddyAllocator::AllocatePages(std::uint64_t count) {
    if (count == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (count > PagesInOrder(MAX_ORDER)) {
        return lib::Err(MemoryError::UnsupportedPageSize);
    }
    return AllocateOrder(OrderFor(count));
}

void BuddyAllocator::FreeOrder(PhysicalPage page, Order order) {
    const LockGuard guard(m_lock);

    KERNEL_REQUIRE(IsReady(), "BuddyAllocator : liberation avant initialisation");
    KERNEL_REQUIRE(order <= MAX_ORDER, "BuddyAllocator : ordre hors bornes");
    KERNEL_REQUIRE(m_metadata->Covers(page),
                   "BuddyAllocator : trame hors de la table de metadonnees");
    KERNEL_REQUIRE(!m_metadata->HasFlag(page, PageFlag::Free),
                   "BuddyAllocator : double liberation");

    // Un bloc d'ordre n mal aligne casserait le calcul du compagnon et
    // fusionnerait des blocs qui ne se touchent pas.
    KERNEL_REQUIRE((page.Index() & (PagesInOrder(order) - 1)) == 0,
                   "BuddyAllocator : bloc non aligne sur son ordre");

    m_free += PagesInOrder(order);

    std::uint64_t frame = page.Index();
    Order         level = order;

    // Remonter tant que le compagnon est libre et de meme ordre.
    while (level < MAX_ORDER) {
        const PhysicalPage buddy{BuddyFrame(frame, level)};
        if (!IsBuddyMergeable(buddy, level)) {
            break;
        }

        RemoveLocked(buddy, level);

        // Le bloc fusionne commence à la plus basse des deux trames.
        frame = ParentFrame(frame, level);
        ++level;
    }

    PushLocked(PhysicalPage{frame}, level);
}

void BuddyAllocator::FreePage(PhysicalPage page) {
    FreeOrder(page, 0);
}

void BuddyAllocator::FreePages(PhysicalPage page, std::uint64_t count) {
    KERNEL_REQUIRE(count != 0, "BuddyAllocator : liberation de zero trame");
    // L'allocation a arrondi a l'ordre superieur : la liberation doit rendre le
    // meme bloc, pas seulement les trames demandees.
    FreeOrder(page, OrderFor(count));
}

std::uint64_t BuddyAllocator::FreeBlockCount(Order order) const {
    const LockGuard guard(m_lock);
    return (order <= MAX_ORDER) ? m_blocks[order] : 0;
}

Order BuddyAllocator::LargestFreeOrder() const {
    const LockGuard guard(m_lock);

    for (Order order = MAX_ORDER + 1; order > 0; --order) {
        if (m_heads[order - 1] != NO_FRAME) {
            return order - 1;
        }
    }
    return MAX_ORDER + 1;
}

} /* namespace aura::kernel::memory */
