#include "hal/hal.hpp"
#include "hal/pci.hpp"
#include "kernel/console.hpp"
#include "kernel/device_tree.hpp"
#include "platform.hpp"
#include "sbi.hpp"

namespace HAL {

namespace {

    using aura::kernel::DeviceTree::Node;
    using aura::kernel::DeviceTree::Property;

    /// Cadence par défaut du compteur `time` sur la machine `virt` de QEMU.
    constexpr std::uint64_t DEFAULT_TIMEBASE_HZ = 10'000'000;
    
    struct Collected {
        bool memory = false;
        aura::kernel::DeviceTree::CpuCollector cpus{};
        aura::kernel::DeviceTree::EcamCollector pci{};
    };

    /**
     * @brief Récepteur des ponts hôtes PCI reconnus par CollectEcam.
     *
     * Le relever ici, et non plus tard, n'est pas un choix de commodité : le
     * Device Tree n'est lisible que pendant EarlyInit, avant que la mémoire ne
     * soit réorganisée. Seule l'adresse est retenue ; la projection et le
     * parcours viendront quand l'espace d'adressage du noyau existera.
     */
    void AddPciHostBridge(std::uint64_t base, std::uint64_t size, std::uint16_t segment,
                          std::uint8_t bus_start, std::uint8_t bus_end) {
        (void)HAL::Pci::detail::AddHostBridge(base, size, segment, bus_start, bus_end);
    }

    /// Récepteur des processeurs reconnus dans l'arbre par CollectCpu.
    void AddProcessor(std::uint64_t hardware_id, bool usable) {
        detail::AddProcessor(hardware_id, usable);
    }

    /// Récepteurs de la topologie de proximité, lue par une seconde passe.
    void AddMemoryNode(std::uint64_t base, std::uint64_t length, std::uint32_t node) {
        detail::AddMemoryAffinity(base, length, node, true);
    }

    void AddCpuNode(std::uint64_t hardware_id, std::uint32_t node) {
        detail::SetProcessorNode(hardware_id, node);
    }

    /// La matrice arrive cellule par cellule : elle est accumulée ici.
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
     * @brief Seconde passe sur l'arbre, dédiée à la topologie de proximité.
     *
     * Elle est séparée de la première pour une raison de fond : rattacher un
     * processeur à un nœud suppose que ce processeur soit déjà déclaré, et rien
     * ne garantit l'ordre des nœuds dans le blob. Deux passes coûtent un
     * parcours de plus à l'amorçage, et évitent d'avoir à mémoriser l'arbre.
     */
    void CollectNumaTopology(const Node& node, const Property& property, void* user) {
        auto& collector = *static_cast<aura::kernel::DeviceTree::NumaCollector*>(user);
        aura::kernel::DeviceTree::CollectNuma(node, property, collector, &AddMemoryNode,
                                        &AddCpuNode, &AddDistance);
    }

    /**
     * @brief Extrait de l'arbre la carte mémoire, la ligne de commande et la
     *        cadence du compteur temps réel.
     */
    void CollectBootInfo(const Node& node, const Property& property, void* user) {
        auto& collected = *static_cast<Collected*>(user);

        // Les harts sont déclarés un niveau plus bas, sous `/cpus`.
        aura::kernel::DeviceTree::CollectCpu(node, property, collected.cpus, &AddProcessor);
        // Les ponts hôtes PCI sont des enfants directs de la racine.
        aura::kernel::DeviceTree::CollectEcam(node, property, collected.pci, &AddPciHostBridge);

        // Les extensions ISA ne sont lisibles nulle part ailleurs : aucun CSR du
        // mode superviseur ne les décrit. Elles vivent sur les nœuds `cpu@N`,
        // **sous** `/cpus` — donc un niveau plus bas que le filtre ci-dessous,
        // qui les écarterait. Tous les cœurs d'une machine portent le même jeu
        // en pratique, et retenir le dernier lu suffit.
        if (aura::kernel::DeviceTree::NodeNameMatches(node.name, "cpu") &&
            aura::kernel::DeviceTree::PropertyNameIs(property, "riscv,isa") &&
            property.length > 0) {
            riscv64::SetIsaString(reinterpret_cast<const char*>(property.value));
            return;
        }

        if (node.depth != aura::kernel::DeviceTree::CHILD_DEPTH) {
            return;
        }

        if (aura::kernel::DeviceTree::NodeNameMatches(node.name, "memory") &&
            aura::kernel::DeviceTree::PropertyNameIs(property, "reg")) {
            // `reg` est une suite de couples (adresse, taille), chacun codé sur
            // le nombre de cellules déclaré par la racine.
            const std::uint32_t pair_size = (node.address_cells + node.size_cells) * 4;
            if (pair_size == 0) {
                return;
            }

            for (std::uint32_t offset = 0; offset + pair_size <= property.length;
                 offset += pair_size) {
                const std::uint64_t base = aura::kernel::DeviceTree::ReadCells(
                    property.value + offset, node.address_cells);
                const std::uint64_t size = aura::kernel::DeviceTree::ReadCells(
                    property.value + offset + node.address_cells * 4, node.size_cells);

                if (detail::AddMemoryRegion(base, size, MemoryType::Usable)) {
                    collected.memory = true;
                }
            }
            return;
        }

        // La cadence du compteur `time` n'est pas normalisée par l'architecture :
        // elle dépend de la carte et n'est connaissable que par cette propriété.
        if (aura::kernel::DeviceTree::NodeNameMatches(node.name, "cpus") &&
            aura::kernel::DeviceTree::PropertyNameIs(property, "timebase-frequency") &&
            property.length >= 4) {
            riscv64::SetTimebaseFrequency(aura::kernel::DeviceTree::ReadBe32(property.value));
            return;
        }

        if (aura::kernel::DeviceTree::NodeNameMatches(node.name, "chosen") &&
            aura::kernel::DeviceTree::PropertyNameIs(property, "bootargs") &&
            property.length > 0) {
            detail::MutableBootInfo().command_line =
                reinterpret_cast<const char*>(property.value);
        }
    }

} /* namespace */

bool EarlyInit(std::uint64_t arg0, std::uint64_t arg1) {
    // arg0 porte le magic Multiboot2 sur x86_64 et n'a pas d'équivalent ici ;
    // la signature reste commune à toutes les architectures.
    (void)arg0;
    // La console vient en premier : sans elle, aucune erreur détectée ensuite ne
    // serait rapportable.
    // `aura::kernel::Console::Init` et non `HAL::Console::Init` : la première ouvre les
    // périphériques et met en service le moteur de terminal, sans lequel
    // l'écran texte ne recevrait rien. Les appeler séparément laisserait une
    // fenêtre où la console existe sans savoir décoder ce qu'on lui donne.
    (void)aura::kernel::Console::Init();
    detail::ResetBootInfo();
    detail::MutableBootInfo().bootloader_name = riscv64::SBI::ImplementationName();
    detail::MutableBootInfo().platform_blob   = arg1;

    riscv64::SetTimebaseFrequency(DEFAULT_TIMEBASE_HZ);

    Collected collected;
    const bool parsed = aura::kernel::DeviceTree::Parse(static_cast<std::uintptr_t>(arg1),
                                                  CollectBootInfo, &collected);

    // Le dernier nœud `cpu@N` de l'arbre n'est suivi d'aucun autre qui le
    // chasserait : c'est ici qu'il est publié.
    aura::kernel::DeviceTree::FlushCpu(collected.cpus, &AddProcessor);
    aura::kernel::DeviceTree::FlushEcam(collected.pci, &AddPciHostBridge);

    // Un arbre muet sur les processeurs ne nous laisse qu'une certitude : le
    // cœur qui exécute ce code existe.
    if (GetBootInfo().processor_count == 0) {
        detail::AddProcessor(CPU::CoreId(), true);
    }

    if (!parsed || !collected.memory) {
        // Sans Device Tree exploitable, on retombe sur la configuration de la
        // machine `virt` de QEMU : 128 Mio de RAM à partir de 0x8000_0000.
        detail::AddMemoryRegion(0x8000'0000, 128ull * 1024 * 1024, MemoryType::Usable);
        return false;
    }

    detail::MutableBootInfo().boot_protocol_valid = true;

    // --- Seconde passe : topologie de proximité ---
    // Elle ne peut avoir lieu qu'une fois les processeurs déclarés.
    {
        aura::kernel::DeviceTree::NumaCollector numa;
        aura::kernel::DeviceTree::Parse(static_cast<std::uintptr_t>(arg1), CollectNumaTopology,
                                  &numa);
        aura::kernel::DeviceTree::FlushNuma(numa, &AddMemoryNode, &AddCpuNode);

        if (g_distance_nodes != 0) {
            detail::SetNumaDistances(&g_distances[0][0], g_distance_nodes);
        }
    }

    // Le firmware SBI occupe le bas de la RAM, avant le noyau : cette zone lui
    // appartient et ne doit jamais être redistribuée.
    const BootInfo& info = GetBootInfo();
    detail::AddMemoryRegion(0x8000'0000, info.kernel_start - 0x8000'0000,
                            MemoryType::Reserved);
    detail::AddMemoryRegion(info.kernel_start, info.kernel_end - info.kernel_start,
                            MemoryType::KernelImage);

    // Le blob lui-même, que OpenSBI place en haut de la RAM : le bus de
    // plateforme le relit après la mise en service du gestionnaire physique.
    detail::AddMemoryRegion(arg1, aura::kernel::DeviceTree::BlobSize(static_cast<std::uintptr_t>(arg1)),
                            MemoryType::Reserved);

    return true;
}

} /* namespace HAL */