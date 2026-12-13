/**
 * @file early_init_2.cpp
 * @brief Initialisation hâtive du noyau et analyse du Device Tree sur l'architecture AArch64.
 */
#include "hal/hal.hpp"
#include "hal/pci.hpp"
#include "kernel/console.hpp"
#include "arch/aarch64/smp.hpp"
#include "kernel/device_tree.hpp"

namespace HAL {

namespace {

    using aarch64::Smp;

    using aura::kernel::DeviceTree::Node;
    using aura::kernel::DeviceTree::Property;

    struct Collected {
        bool memory = false;
        aura::kernel::DeviceTree::CpuCollector  cpus{};
        aura::kernel::DeviceTree::EcamCollector pci{};
    };

    /**
     * @brief Récepteur des ponts hôtes PCI reconnus par CollectEcam.
     *
     * Le relever ici, et non plus tard, n'est pas un choix de commodité : le
     * Device Tree n'est lisible que pendant EarlyInit, avant que la mémoire ne
     * soit réorganisée. Seule l'adresse est retenue ; la projection et le
     * parcours viendront quand l'espace d'adressage du noyau existera.
     * 
     * @param base Adresse de base MMIO.
     * @param size Taille de la fenêtre.
     * @param segment Numéro de segment PCI.
     * @param bus_start Bus de début.
     * @param bus_end Bus de fin.
     */
    void AddPciHostBridge(std::uint64_t base, std::uint64_t size, std::uint16_t segment,
                          std::uint8_t bus_start, std::uint8_t bus_end) {
        (void)HAL::Pci::detail::AddHostBridge(base, size, segment, bus_start, bus_end);
    }

    /**
     * @brief Récepteur des processeurs reconnus dans l'arbre par CollectCpu.
     * @param hardware_id Identifiant matériel du processeur.
     * @param usable Vrai si le processeur est utilisable.
     */
    void AddProcessor(std::uint64_t hardware_id, bool usable) {
        detail::AddProcessor(hardware_id, usable);
    }

    /**
     * @brief Récepteurs de la topologie de proximité, lue par une seconde passe.
     * @param base Adresse de base de la mémoire.
     * @param length Longueur de la région.
     * @param node Numéro du nœud NUMA.
     */
    void AddMemoryNode(std::uint64_t base, std::uint64_t length, std::uint32_t node) {
        detail::AddMemoryAffinity(base, length, node, true);
    }

    /**
     * @brief Associe un processeur à un nœud NUMA.
     * @param hardware_id Identifiant matériel du processeur.
     * @param node Numéro du nœud NUMA.
     */
    void AddCpuNode(std::uint64_t hardware_id, std::uint32_t node) {
        detail::SetProcessorNode(hardware_id, node);
    }

    /// La matrice arrive cellule par cellule : elle est accumulée ici.
    std::uint8_t g_distances[HAL::MAX_NUMA_NODES][HAL::MAX_NUMA_NODES];
    std::size_t  g_distance_nodes = 0;

    /**
     * @brief Enregistre une distance de proximité NUMA entre deux nœuds.
     * @param from Nœud source.
     * @param to Nœud destination.
     * @param distance Distance métrique.
     */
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
     * 
     * @param node Nœud courant du Device Tree.
     * @param property Propriété courante.
     * @param user Données utilisateur.
     */
    void CollectNumaTopology(const Node& node, const Property& property, void* user) {
        auto& collector = *static_cast<aura::kernel::DeviceTree::NumaCollector*>(user);
        aura::kernel::DeviceTree::CollectNuma(node, property, collector, &AddMemoryNode,
                                        &AddCpuNode, &AddDistance);
    }

    /**
     * @brief Extrait de l'arbre les informations dont BootInfo a besoin : la
     *        carte mémoire, la liste des processeurs et la ligne de commande.
     * @param node Nœud courant du Device Tree.
     * @param property Propriété courante.
     * @param user Données utilisateur.
     */
    void CollectBootInfo(const Node& node, const Property& property, void* user) {
        auto& collected = *static_cast<Collected*>(user);

        // Les processeurs sont déclarés un niveau plus bas, sous `/cpus`.
        aura::kernel::DeviceTree::CollectCpu(node, property, collected.cpus, &AddProcessor);
        // Les ponts hôtes PCI sont des enfants directs de la racine.
        aura::kernel::DeviceTree::CollectEcam(node, property, collected.pci, &AddPciHostBridge);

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

        // Le conduit d'appel PSCI : « hvc » si le firmware réside en EL2, « smc »
        // s'il est en EL3. Se tromper arrête la machine sans un mot.
        if (aura::kernel::DeviceTree::NodeNameMatches(node.name, "psci") &&
            aura::kernel::DeviceTree::PropertyNameIs(property, "method")) {
            if (aura::kernel::DeviceTree::PropertyValueIs(property, "smc")) {
                Smp::SetConduit(Smp::Conduit::Smc);
            } else if (aura::kernel::DeviceTree::PropertyValueIs(property, "hvc")) {
                Smp::SetConduit(Smp::Conduit::Hvc);
            }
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
    // arg0 n'a pas d'équivalent AArch64 (il porte le magic Multiboot2 sur x86) ;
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
    detail::MutableBootInfo().bootloader_name = "firmware (Device Tree)";
    detail::MutableBootInfo().platform_blob   = arg1;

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
        // machine `virt` de QEMU : 128 Mio de RAM à partir de 0x4000_0000.
        detail::AddMemoryRegion(0x4000'0000, 128ull * 1024 * 1024, MemoryType::Usable);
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

    // L'image du noyau est marquée pour que le futur gestionnaire de mémoire
    // physique ne la distribue jamais.
    const BootInfo& info = GetBootInfo();
    detail::AddMemoryRegion(info.kernel_start, info.kernel_end - info.kernel_start,
                            MemoryType::KernelImage);

    // Le blob lui-même : QEMU le dépose en RAM utilisable, et rien ne
    // l'annonçait jusqu'ici. Il ne servait qu'à l'amorçage ; le bus de
    // plateforme le relit après la mise en service du gestionnaire physique,
    // qui l'aurait distribué entre-temps.
    detail::AddMemoryRegion(arg1, aura::kernel::DeviceTree::BlobSize(static_cast<std::uintptr_t>(arg1)),
                            MemoryType::Reserved);

    return true;
}

} /* namespace HAL */