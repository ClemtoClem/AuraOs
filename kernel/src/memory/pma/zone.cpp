#include "memory/pma/zone.hpp"

#include "memory/pma/memory_map.hpp"

namespace kernel::memory {

namespace {

    PhysicalMemoryManager g_physical_memory;

} /* namespace */

const char* Describe(PhysicalZone zone) {
    switch (zone) {
    case PhysicalZone::DMA:    return "DMA";
    case PhysicalZone::DMA32:  return "DMA32";
    case PhysicalZone::Normal: return "Normal";
    case PhysicalZone::Count:  break;
    }
    return "?";
}

PhysicalRange PhysicalMemoryManager::ZoneRange(PhysicalZone zone) {
    switch (zone) {
    case PhysicalZone::DMA:
        return PhysicalRange::FromBounds(PhysicalAddress{0},
                                         PhysicalAddress{arch::Memory::DMA_LIMIT});
    case PhysicalZone::DMA32:
        return PhysicalRange::FromBounds(PhysicalAddress{arch::Memory::DMA_LIMIT},
                                         PhysicalAddress{arch::Memory::DMA32_LIMIT});
    case PhysicalZone::Normal:
        return PhysicalRange::FromBounds(PhysicalAddress{arch::Memory::DMA32_LIMIT},
                                         PhysicalAddress{PhysicalAddress::MAXIMUM});
    case PhysicalZone::Count:
        break;
    }
    return PhysicalRange{};
}

MemoryStatus PhysicalMemoryManager::ReleaseToZones(PhysicalRange range) {
    // Une plage peut chevaucher plusieurs zones : on la decoupe sur leurs
    // frontieres plutot que de la refuser.
    for (std::size_t index = 0; index < ZONE_COUNT; ++index) {
        const auto zone      = static_cast<PhysicalZone>(index);
        const auto fragment  = range.Intersection(ZoneRange(zone));

        if (fragment.IsEmpty()) {
            continue;
        }

        const auto status = AllocatorFor(zone).Release(fragment);
        if (status.IsError()) {
            return status;
        }
    }
    return {};
}

MemoryStatus PhysicalMemoryManager::Initialise(const HAL::BootInfo& info,
                                               BootstrapAllocator& bootstrap) {
    if (m_ready) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (!bootstrap.IsActive()) {
        return lib::Err(MemoryError::InvalidState);
    }

    // --- Table de metadonnees ---
    // Dimensionnee sur les seules regions utilisables. Voir la note de
    // page_metadata.hpp : se fier a la borne haute de la carte reserverait ici
    // 4 Gio de metadonnees pour decrire 128 Mio de RAM.
    const PhysicalRange span = UsableFrameSpan(info);
    if (span.IsEmpty()) {
        return lib::Err(MemoryError::OutOfMemory);
    }

    const auto metadata_status = m_metadata.Initialise(span, bootstrap);
    if (metadata_status.IsError()) {
        return metadata_status;
    }

    for (std::size_t index = 0; index < ZONE_COUNT; ++index) {
        const auto status = m_zones[index].Initialise(m_metadata);
        if (status.IsError()) {
            return status;
        }
    }

    // --- Ce qu'il ne faut pas distribuer ---
    ObstacleSet obstacles = ObstacleSet::FromBootInfo(info);

    // La part de la reserve d'amorcage deja consommee contient la table de
    // metadonnees qu'on vient d'allouer : la distribuer reviendrait a la faire
    // ecraser par le premier appelant venu. Elle rejoint donc les obstacles,
    // *avant* tout versement — un allocateur binaire ayant deja fusionne ses
    // blocs, il serait impossible de l'en retrancher apres coup.
    const PhysicalRange consumed = PhysicalRange::FromBounds(
        bootstrap.Arena().Start(), bootstrap.Remaining().Start());

    if (!obstacles.Add(consumed)) {
        // Capacite depassee : echouer bruyamment plutot que de distribuer de la
        // memoire interdite.
        return lib::Err(MemoryError::InvalidState);
    }

    // --- Versement ---
    MemoryStatus outcome{};
    ForEachUsableRegion(info, [&](PhysicalRange usable) {
        obstacles.ForEachGap(usable, [&](PhysicalRange gap) {
            const auto status = ReleaseToZones(gap);
            if (status.IsError() && outcome.IsOk()) {
                outcome = status;
            }
        });
    });

    if (outcome.IsError()) {
        return outcome;
    }

    // L'allocateur d'amorcage n'a plus lieu d'etre : son reliquat vient d'etre
    // verse avec le reste de sa region.
    bootstrap.Retire();

    m_ready = true;
    return {};
}

MemoryResult<PhysicalPage> PhysicalMemoryManager::AllocateOrder(
    Order order, const PhysicalAllocationConstraints& constraints) {
    if (!m_ready) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (constraints.alignment == 0 ||
        (constraints.alignment & (constraints.alignment - 1)) != 0) {
        return lib::Err(MemoryError::InvalidAlignment);
    }

    // --- Alignement ---
    // Un bloc binaire d'ordre n est aligne sur 2^n trames, ni plus ni moins.
    // Exiger davantage ne se satisfait pas en tirant au sort jusqu'a tomber
    // juste : il faut demander un bloc assez grand pour que son alignement
    // naturel suffise. On paie la difference en fragmentation interne, ce qui
    // est le compromis habituel d'un allocateur binaire.
    const std::uint64_t alignment_pages = constraints.alignment >> Page::SHIFT;
    const Order alignment_order = (alignment_pages > 1) ? OrderFor(alignment_pages) : 0;
    const Order effective = (alignment_order > order) ? alignment_order : order;

    if (effective > BuddyAllocator::MAX_ORDER) {
        return lib::Err(MemoryError::UnsupportedPageSize);
    }

    // --- Borne d'adresse ---
    // Elle se traduit directement en choix de zone : demander de la memoire
    // sous 4 Gio revient a demander la zone DMA32. Verifier apres coup et
    // rendre le bloc conduirait a echouer sur une machine qui dispose pourtant
    // de la memoire voulue, simplement parce que le premier bloc tire etait
    // trop haut.
    PhysicalZone highest = constraints.zone;
    const PhysicalZone reachable = ZoneOf(constraints.max_address);
    if (static_cast<int>(reachable) < static_cast<int>(highest)) {
        highest = reachable;
    }

    // Le repli descend vers les zones basses : de la memoire ordinaire peut
    // toujours etre servie depuis la zone DMA, jamais l'inverse.
    for (int index = static_cast<int>(highest); index >= 0; --index) {
        const auto zone = static_cast<PhysicalZone>(index);

        const auto page = AllocatorFor(zone).AllocateOrder(effective);
        if (page.IsError()) {
            continue;
        }

        // La zone borne deja l'adresse haute a la granularite de la zone ; ce
        // controle rattrape le cas ou max_address tombe au milieu d'une zone.
        const PhysicalAddress last =
            page.Value().Address() + (PagesInOrder(effective) << Page::SHIFT) - 1;
        if (last > constraints.max_address) {
            AllocatorFor(zone).FreeOrder(page.Value(), effective);
            continue;
        }

        return page;
    }

    return lib::Err(MemoryError::OutOfMemory);
}

MemoryResult<PhysicalPage> PhysicalMemoryManager::AllocatePage(PhysicalZone zone) {
    return AllocateOrder(0, PhysicalAllocationConstraints{.zone = zone});
}

MemoryResult<PhysicalPage> PhysicalMemoryManager::AllocatePages(
    std::uint64_t count, const PhysicalAllocationConstraints& constraints) {
    if (count == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    return AllocateOrder(OrderFor(count), constraints);
}

void PhysicalMemoryManager::FreeOrder(PhysicalPage page, Order order) {
    KERNEL_REQUIRE(m_ready, "PhysicalMemoryManager : liberation avant initialisation");
    KERNEL_REQUIRE(m_metadata.Covers(page),
                   "PhysicalMemoryManager : trame hors de la memoire geree");

    // L'ordre reellement alloue est celui qu'a enregistre l'allocateur binaire,
    // et il peut depasser celui demande : une contrainte d'alignement severe
    // fait servir un bloc plus grand. Rendre l'ordre demande libererait alors
    // moins que ce qui a ete pris, et la difference serait perdue a jamais.
    const Order actual = m_metadata.At(page).order;
    KERNEL_REQUIRE(actual >= order,
                   "PhysicalMemoryManager : liberation d'un bloc plus grand qu'alloue");

    AllocatorFor(ZoneOf(page.Address())).FreeOrder(page, actual);
}

void PhysicalMemoryManager::FreePage(PhysicalPage page) {
    FreeOrder(page, 0);
}

void PhysicalMemoryManager::FreePages(PhysicalPage page, std::uint64_t count) {
    KERNEL_REQUIRE(count != 0, "PhysicalMemoryManager : liberation de zero trame");
    FreeOrder(page, OrderFor(count));
}

void PhysicalMemoryManager::ReleaseReference(PhysicalPage page) {
    if (m_metadata.Release(page) == 0) {
        // Dernier detenteur : la trame retourne a sa zone, avec l'ordre sous
        // lequel elle avait ete allouee.
        FreeOrder(page, m_metadata.At(page).order);
    }
}

std::uint64_t PhysicalMemoryManager::FreePageCount(PhysicalZone zone) const {
    return AllocatorFor(zone).FreePageCount();
}

std::uint64_t PhysicalMemoryManager::TotalPageCount(PhysicalZone zone) const {
    return AllocatorFor(zone).TotalPageCount();
}

std::uint64_t PhysicalMemoryManager::FreePageCount() const {
    std::uint64_t total = 0;
    for (const auto& zone : m_zones) {
        total += zone.FreePageCount();
    }
    return total;
}

std::uint64_t PhysicalMemoryManager::TotalPageCount() const {
    std::uint64_t total = 0;
    for (const auto& zone : m_zones) {
        total += zone.TotalPageCount();
    }
    return total;
}

PhysicalMemoryManager& PhysicalMemory() {
    return g_physical_memory;
}

} /* namespace kernel::memory */
