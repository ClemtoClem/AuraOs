#include "hal/hal.hpp"
#include "kernel/device_tree.hpp"

namespace HAL {

namespace {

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
    // coeur qui execute ce code existe.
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

    // L'image du noyau est marquee pour que le futur gestionnaire de memoire
    // physique ne la distribue jamais.
    const BootInfo& info = GetBootInfo();
    detail::AddMemoryRegion(info.kernel_start, info.kernel_end - info.kernel_start,
                            MemoryType::KernelImage);

    return true;
}

} /* namespace HAL */
