#include "memory/pma/numa.hpp"

#include "memory/pma/memory_map.hpp"

namespace aura::kernel::memory {

namespace {

    NumaTopology g_numa;

} /* namespace */

lib::Option<NodeId> NumaTopology::Lookup(std::uint32_t firmware_id) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_firmware_id[index] == firmware_id) {
            return lib::MakeSome(NodeId{static_cast<NodeId::ValueType>(index)});
        }
    }
    return lib::NONE;
}

NodeId NumaTopology::Intern(std::uint32_t firmware_id) {
    const auto existing = Lookup(firmware_id);
    if (existing.IsSome()) {
        return existing.Unwrap();
    }
    if (m_count >= MAX_NODES) {
        // Au-dela de ce que cette compilation decrit, tout retombe sur le
        // premier noeud : c'est faux, mais borne et sans danger.
        return FIRST_NODE;
    }

    m_firmware_id[m_count] = firmware_id;
    return NodeId{static_cast<NodeId::ValueType>(m_count++)};
}

void NumaTopology::Initialise(const HAL::BootInfo& info) {
    m_count         = 0;
    m_range_count   = 0;
    m_has_distances = false;

    // --- Plages declarees par le firmware ---
    for (std::size_t index = 0; index < info.memory_affinity_count; ++index) {
        const HAL::MemoryAffinity& affinity = info.memory_affinities[index];
        if (!affinity.usable || affinity.length == 0) {
            continue;
        }
        if (m_range_count >= MAX_NODE_RANGES) {
            break;
        }

        const NodeId node = Intern(affinity.node);
        m_ranges[m_range_count++] = NodeRange{
            PhysicalRange::FromLength(PhysicalAddress{affinity.base}, affinity.length),
            node};
    }

    // --- Machine sans NUMA : un nœud unique couvrant tout ---
    //
    // Ce n'est pas un repli par defaut mais la description exacte d'une machine
    // ordinaire. Le reste du noyau suit alors le meme chemin de code que sur une
    // machine a quatre sockets.
    if (m_range_count == 0) {
        const NodeId node = Intern(0);
        ForEachUsableRegion(info, [&](PhysicalRange region) {
            if (m_range_count < MAX_NODE_RANGES && !region.IsEmpty()) {
                m_ranges[m_range_count++] = NodeRange{region, node};
            }
        });
    }

    if (m_count == 0) {
        (void)Intern(0);
    }

    // --- Rattachement des processeurs ---
    for (std::size_t index = 0; index < HAL::MAX_PROCESSORS; ++index) {
        m_cpu_node[index] = FIRST_NODE;
    }
    for (std::size_t index = 0; index < info.processor_count; ++index) {
        const auto node = Lookup(info.processor_node[index]);
        m_cpu_node[index] = node.IsSome() ? node.Unwrap() : FIRST_NODE;
    }

    // --- Distances ---
    if (info.numa_distance_nodes != 0) {
        for (std::size_t from = 0; from < m_count; ++from) {
            for (std::size_t to = 0; to < m_count; ++to) {
                const std::uint32_t source = m_firmware_id[from];
                const std::uint32_t target = m_firmware_id[to];
                if (source < info.numa_distance_nodes && target < info.numa_distance_nodes) {
                    m_distance[from][to] = info.numa_distances[source][target];
                }
            }
        }
        m_has_distances = true;
    }
}

lib::Option<NodeId> NumaTopology::NodeOf(PhysicalAddress address) const {
    for (std::size_t index = 0; index < m_range_count; ++index) {
        if (m_ranges[index].range.Contains(address)) {
            return lib::MakeSome(m_ranges[index].node);
        }
    }
    return lib::NONE;
}

NodeId NumaTopology::NodeOfCpu(std::size_t logical_cpu) const {
    if (logical_cpu >= HAL::MAX_PROCESSORS) {
        return FIRST_NODE;
    }
    return m_cpu_node[logical_cpu];
}

std::uint8_t NumaTopology::Distance(NodeId from, NodeId to) const {
    if (!from.IsValid() || !to.IsValid() ||
        from.Index() >= m_count || to.Index() >= m_count) {
        return REMOTE_DISTANCE;
    }
    if (from == to) {
        return LOCAL_DISTANCE;
    }
    if (!m_has_distances || m_distance[from.Index()][to.Index()] == 0) {
        // Sans matrice, tout ce qui n'est pas local est suppose equidistant.
        // C'est faux sur une grande machine, mais c'est la seule chose qu'on
        // sache — et l'ordre de repli reste alors celui de la numerotation.
        return REMOTE_DISTANCE;
    }
    return m_distance[from.Index()][to.Index()];
}

std::size_t NumaTopology::FallbackOrder(NodeId from, NodeId (&order)[MAX_NODES]) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        order[index] = NodeId{static_cast<NodeId::ValueType>(index)};
    }

    // Tri par insertion sur la distance au noeud de depart. La table compte au
    // plus huit noeuds : rien de plus elabore ne se justifie, et un tri par
    // insertion est stable — a distance egale, l'ordre de numerotation decide,
    // ce qui rend le resultat reproductible.
    for (std::size_t index = 1; index < m_count; ++index) {
        const NodeId       current  = order[index];
        const std::uint8_t distance = Distance(from, current);

        std::size_t position = index;
        while (position > 0 && Distance(from, order[position - 1]) > distance) {
            order[position] = order[position - 1];
            --position;
        }
        order[position] = current;
    }

    return m_count;
}

NumaTopology& Numa() {
    return g_numa;
}

} /* namespace aura::kernel::memory */
