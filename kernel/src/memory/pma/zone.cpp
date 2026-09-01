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

MemoryStatus PhysicalMemoryManager::ReleaseToNode(PhysicalRange range, NodeId node) {
    // Une plage peut chevaucher plusieurs zones : on la decoupe sur leurs
    // frontieres plutot que de la refuser.
    for (std::size_t index = 0; index < ZONE_COUNT; ++index) {
        const auto zone     = static_cast<PhysicalZone>(index);
        const auto fragment = range.Intersection(ZoneRange(zone));

        if (fragment.IsEmpty()) {
            continue;
        }

        const auto status = AllocatorFor(node, zone).Release(fragment);
        if (status.IsError()) {
            return status;
        }
    }
    return {};
}

MemoryStatus PhysicalMemoryManager::ReleaseToZones(PhysicalRange range) {
    // Le decoupage se fait d'abord par noeud, puis par zone. L'ordre importe :
    // une plage a cheval sur deux noeuds versee en bloc rendrait fausses toutes
    // les reponses ulterieures de NodeOf, sans le moindre symptome visible.
    const NumaTopology& numa = Numa();

    for (std::size_t index = 0; index < numa.RangeCount(); ++index) {
        const auto& described = numa.RangeAt(index);
        const auto  fragment  = range.Intersection(described.range);

        if (fragment.IsEmpty()) {
            continue;
        }

        const auto status = ReleaseToNode(fragment, described.node);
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

    // --- Topologie de proximite ---
    // Elle vient en premier : le versement des plages dans les allocateurs a
    // besoin de savoir a quel noeud chaque adresse appartient, et elle ne
    // depend que de la carte memoire.
    Numa().Initialise(info);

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

    // Un allocateur binaire par couple (noeud, zone). Ceux des noeuds que la
    // machine ne declare pas restent vides et ne coutent que leur en-tete.
    for (std::size_t node = 0; node < MAX_NODES; ++node) {
        for (std::size_t zone = 0; zone < ZONE_COUNT; ++zone) {
            const auto status = m_zones[node][zone].Initialise(m_metadata);
            if (status.IsError()) {
                return status;
            }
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

    // --- Noeuds ---
    // La politique de placement fixe l'ordre d'essai. Elle ne change jamais le
    // fait qu'une allocation puisse reussir ailleurs — sauf Bind, qui l'interdit
    // explicitement, et c'est tout son objet.
    NodeId candidates[MAX_NODES];
    const std::size_t nodes = NodeOrder(constraints, candidates);

    for (std::size_t rank = 0; rank < nodes; ++rank) {
        const auto page = AllocateInNode(candidates[rank], effective, constraints);
        if (page.IsOk()) {
            // Le rang zero est le noeud vise : tout le reste est un eloignement,
            // et c'est la seule mesure qui dise si la politique fonctionne.
            if (rank == 0) {
                m_local.FetchAdd(1, MemoryOrder::Relaxed);
            } else {
                m_remote.FetchAdd(1, MemoryOrder::Relaxed);
            }
            return page;
        }

        if (constraints.numa.policy == MemoryPolicy::Bind) {
            // Se replier trahirait la contrainte : l'appelant a demande ce
            // noeud precisement parce qu'aucun autre ne convient.
            break;
        }
    }

    return lib::Err(MemoryError::OutOfMemory);
}

std::size_t PhysicalMemoryManager::NodeOrder(
    const PhysicalAllocationConstraints& constraints, NodeId (&order)[MAX_NODES]) {
    const NumaTopology& numa = Numa();

    switch (constraints.numa.policy) {
    case MemoryPolicy::Bind:
        if (constraints.numa.node.IsValid() &&
            constraints.numa.node.Index() < numa.Count()) {
            order[0] = constraints.numa.node;
            return 1;
        }
        // Un noeud invalide en Bind n'a pas de repli raisonnable : le premier
        // noeud est le seul choix qui ne soit pas arbitraire.
        order[0] = FIRST_NODE;
        return 1;

    case MemoryPolicy::Preferred:
        if (constraints.numa.node.IsValid() &&
            constraints.numa.node.Index() < numa.Count()) {
            return numa.FallbackOrder(constraints.numa.node, order);
        }
        return numa.FallbackOrder(FIRST_NODE, order);

    case MemoryPolicy::Interleave: {
        // Chaque allocation part d'un noeud different, puis se replie comme les
        // autres : repartir la bande passante ne doit pas rendre l'echec plus
        // probable.
        const std::uint64_t turn = m_interleave.FetchAdd(1, MemoryOrder::Relaxed);
        const auto start = static_cast<NodeId::ValueType>(turn % numa.Count());
        return numa.FallbackOrder(NodeId{start}, order);
    }

    case MemoryPolicy::Default:
        break;
    }

    // Par defaut, le noeud du coeur courant. Tant qu'un seul coeur s'execute,
    // c'est toujours celui du coeur d'amorcage — le CpuId n'est pas consulte
    // ici pour ne pas faire dependre le gestionnaire physique de la topologie
    // des processeurs, dont il n'a pas besoin par ailleurs.
    return numa.FallbackOrder(numa.NodeOfCpu(0), order);
}

MemoryResult<PhysicalPage> PhysicalMemoryManager::AllocateInNode(
    NodeId node, Order order, const PhysicalAllocationConstraints& constraints) {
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

        const auto page = AllocatorFor(node, zone).AllocateOrder(order);
        if (page.IsError()) {
            continue;
        }

        // La zone borne deja l'adresse haute a la granularite de la zone ; ce
        // controle rattrape le cas ou max_address tombe au milieu d'une zone.
        const PhysicalAddress last =
            page.Value().Address() + (PagesInOrder(order) << Page::SHIFT) - 1;
        if (last > constraints.max_address) {
            AllocatorFor(node, zone).FreeOrder(page.Value(), order);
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

    AllocatorFor(NodeOfAddress(page.Address()), ZoneOf(page.Address()))
        .FreeOrder(page, actual);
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
    std::uint64_t total = 0;
    for (std::size_t node = 0; node < MAX_NODES; ++node) {
        total += m_zones[node][static_cast<std::size_t>(zone)].FreePageCount();
    }
    return total;
}

std::uint64_t PhysicalMemoryManager::TotalPageCount(PhysicalZone zone) const {
    std::uint64_t total = 0;
    for (std::size_t node = 0; node < MAX_NODES; ++node) {
        total += m_zones[node][static_cast<std::size_t>(zone)].TotalPageCount();
    }
    return total;
}

std::uint64_t PhysicalMemoryManager::FreePageCount(NodeId node) const {
    if (!node.IsValid() || node.Index() >= MAX_NODES) {
        return 0;
    }

    std::uint64_t total = 0;
    for (std::size_t zone = 0; zone < ZONE_COUNT; ++zone) {
        total += m_zones[node.Index()][zone].FreePageCount();
    }
    return total;
}

std::uint64_t PhysicalMemoryManager::TotalPageCount(NodeId node) const {
    if (!node.IsValid() || node.Index() >= MAX_NODES) {
        return 0;
    }

    std::uint64_t total = 0;
    for (std::size_t zone = 0; zone < ZONE_COUNT; ++zone) {
        total += m_zones[node.Index()][zone].TotalPageCount();
    }
    return total;
}

std::uint64_t PhysicalMemoryManager::FreePageCount() const {
    std::uint64_t total = 0;
    for (const auto& node : m_zones) {
        for (const auto& zone : node) {
            total += zone.FreePageCount();
        }
    }
    return total;
}

std::uint64_t PhysicalMemoryManager::TotalPageCount() const {
    std::uint64_t total = 0;
    for (const auto& node : m_zones) {
        for (const auto& zone : node) {
            total += zone.TotalPageCount();
        }
    }
    return total;
}

PhysicalMemoryManager& PhysicalMemory() {
    return g_physical_memory;
}

} /* namespace kernel::memory */
