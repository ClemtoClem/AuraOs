#include "hal/hal.hpp"
#include "arch/aarch64/smp.hpp"
#include "kernel/device_tree.hpp"

namespace HAL {

namespace {

    using aarch64::Smp;

    using kernel::DeviceTree::Node;
    using kernel::DeviceTree::Property;

    struct Collected {
        bool                              memory = false;
        kernel::DeviceTree::CpuCollector  cpus{};
    };

    /// Recepteur des processeurs reconnus dans l'arbre par CollectCpu.
    void AddProcessor(std::uint64_t hardware_id, bool usable) {
        detail::AddProcessor(hardware_id, usable);
    }

    /// Recepteurs de la topologie de proximite, lue par une seconde passe.
    void AddMemoryNode(std::uint64_t base, std::uint64_t length, std::uint32_t node) {
        detail::AddMemoryAffinity(base, length, node, true);
    }

    void AddCpuNode(std::uint64_t hardware_id, std::uint32_t node) {
        detail::SetProcessorNode(hardware_id, node);
    }

    /// La matrice arrive cellule par cellule : elle est accumulee ici.
    std::uint8_t g_distances[HAL::MAX_NUMA_NODES][HAL::MAX_NUMA_NODES];
    std::size_t  g_distance_nodes = 0;

    void AddDistance(std::uint32_t from, std::uint32_t to, std::uint32_t distance) {
        if (from >= HAL::MAX_NUMA_NODES || to >= HAL::MAX_NUMA_NODES) {
            return;
        }
        g_distances[from][to] = static_cast<std::uint8_t>(
            distance > 0xFF ? 0xFF : distance);

        const std::size_t seen = (from > to ? from : to) + 1;
        if (seen > g_distance_nodes) {
            g_distance_nodes = seen;
        }
    }

    /**
     * @brief Seconde passe sur l'arbre, dediee à la topologie de proximite.
     *
     * Elle est separee de la premiere pour une raison de fond : rattacher un
     * processeur à un nœud suppose que ce processeur soit deja declare, et rien
     * ne garantit l'ordre des nœuds dans le blob. Deux passes coutent un
     * parcours de plus a l'amorçage, et evitent d'avoir a memoriser l'arbre.
     */
    void CollectNumaTopology(const Node& node, const Property& property, void* user) {
        auto& collector = *static_cast<kernel::DeviceTree::NumaCollector*>(user);
        kernel::DeviceTree::CollectNuma(node, property, collector, &AddMemoryNode,
                                        &AddCpuNode, &AddDistance);
    }

    /**
     * @brief Extrait de l'arbre les informations dont BootInfo a besoin : la
     *        carte memoire, la liste des processeurs et la ligne de commande.
     */
    void CollectBootInfo(const Node& node, const Property& property, void* user) {
        auto& collected = *static_cast<Collected*>(user);

        // Les processeurs sont declares un niveau plus bas, sous `/cpus`.
        kernel::DeviceTree::CollectCpu(node, property, collected.cpus, &AddProcessor);

        if (node.depth != kernel::DeviceTree::CHILD_DEPTH) {
            return;
        }

        if (kernel::DeviceTree::NodeNameMatches(node.name, "memory") &&
            kernel::DeviceTree::PropertyNameIs(property, "reg")) {
            // `reg` est une suite de couples (adresse, taille), chacun code sur
            // le nombre de cellules declare par la racine.
            const std::uint32_t pair_size = (node.address_cells + node.size_cells) * 4;
            if (pair_size == 0) {
                return;
            }

            for (std::uint32_t offset = 0; offset + pair_size <= property.length;
                 offset += pair_size) {
                const std::uint64_t base = kernel::DeviceTree::ReadCells(
                    property.value + offset, node.address_cells);
                const std::uint64_t size = kernel::DeviceTree::ReadCells(
                    property.value + offset + node.address_cells * 4, node.size_cells);

                if (detail::AddMemoryRegion(base, size, MemoryType::Usable)) {
                    collected.memory = true;
                }
            }
            return;
        }

        // Le conduit d'appel PSCI : « hvc » si le firmware reside en EL2, « smc »
        // s'il est en EL3. Se tromper arrete la machine sans un mot.
        if (kernel::DeviceTree::NodeNameMatches(node.name, "psci") &&
            kernel::DeviceTree::PropertyNameIs(property, "method")) {
            if (kernel::DeviceTree::PropertyValueIs(property, "smc")) {
                Smp::SetConduit(Smp::Conduit::Smc);
            } else if (kernel::DeviceTree::PropertyValueIs(property, "hvc")) {
                Smp::SetConduit(Smp::Conduit::Hvc);
            }
            return;
        }

        if (kernel::DeviceTree::NodeNameMatches(node.name, "chosen") &&
            kernel::DeviceTree::PropertyNameIs(property, "bootargs") &&
            property.length > 0) {
            detail::MutableBootInfo().command_line =
                reinterpret_cast<const char*>(property.value);
        }
    }

} /* namespace */

bool EarlyInit(std::uint64_t arg0, std::uint64_t arg1) {
    // arg0 n'a pas d'equivalent AArch64 (il porte le magic Multiboot2 sur x86) ;
    // la signature reste commune a toutes les architectures.
    (void)arg0;

    // La console vient en premier : sans elle, aucune erreur detectee ensuite ne
    // serait rapportable.
    Console::Init();

    detail::ResetBootInfo();
    detail::MutableBootInfo().bootloader_name = "firmware (Device Tree)";
    detail::MutableBootInfo().platform_blob   = arg1;

    Collected collected;
    const bool parsed = kernel::DeviceTree::Parse(static_cast<std::uintptr_t>(arg1),
                                                  CollectBootInfo, &collected);

    // Le dernier noeud `cpu@N` de l'arbre n'est suivi d'aucun autre qui le
    // chasserait : c'est ici qu'il est publie.
    kernel::DeviceTree::FlushCpu(collected.cpus, &AddProcessor);

    // Un arbre muet sur les processeurs ne nous laisse qu'une certitude : le
    // cœur qui execute ce code existe.
    if (GetBootInfo().processor_count == 0) {
        detail::AddProcessor(CPU::CoreId(), true);
    }

    if (!parsed || !collected.memory) {
        // Sans Device Tree exploitable, on retombe sur la configuration de la
        // machine `virt` de QEMU : 128 Mio de RAM a partir de 0x4000_0000.
        detail::AddMemoryRegion(0x4000'0000, 128ull * 1024 * 1024, MemoryType::Usable);
        return false;
    }

    detail::MutableBootInfo().boot_protocol_valid = true;

    // --- Seconde passe : topologie de proximite ---
    // Elle ne peut avoir lieu qu'une fois les processeurs declares.
    {
        kernel::DeviceTree::NumaCollector numa;
        kernel::DeviceTree::Parse(static_cast<std::uintptr_t>(arg1), CollectNumaTopology,
                                  &numa);
        kernel::DeviceTree::FlushNuma(numa, &AddMemoryNode, &AddCpuNode);

        if (g_distance_nodes != 0) {
            detail::SetNumaDistances(&g_distances[0][0], g_distance_nodes);
        }
    }

    // L'image du noyau est marquee pour que le futur gestionnaire de memoire
    // physique ne la distribue jamais.
    const BootInfo& info = GetBootInfo();
    detail::AddMemoryRegion(info.kernel_start, info.kernel_end - info.kernel_start,
                            MemoryType::KernelImage);

    return true;
}

} /* namespace HAL */
