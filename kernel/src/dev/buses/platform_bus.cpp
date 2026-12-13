#include "dev/buses/platform_bus.hpp"

#include "dev/manager.hpp"
#include "hal/boot_info.hpp"
#include "kernel/device_tree.hpp"
#include "kernel/string.hpp"
#include "memory/vmm/page_table.hpp"

namespace aura::kernel::dev {

namespace {

    namespace DT = aura::kernel::DeviceTree;

    /**
     * @brief Ce qui s'accumule pendant la visite d'un nœud.
     *
     * Le parcours rend les propriétés une à une ; un nœud n'est complet que
     * lorsque la première propriété du suivant arrive. Les vues pointent dans
     * le blob, qui vit plus longtemps que le parcours.
     */
    struct Collector {
        DriverManager* manager = nullptr;
        Device*        root    = nullptr;

        // --- Nœud en cours ---
        const char*         node          = nullptr;
        const char*         parent        = nullptr;
        int                 depth         = 0;
        std::uint32_t       address_cells = 2;
        std::uint32_t       size_cells    = 2;
        const std::uint8_t* compatible    = nullptr;
        std::uint32_t       compatible_length = 0;
        const std::uint8_t* reg           = nullptr;
        std::uint32_t       reg_length    = 0;
        const std::uint8_t* interrupts    = nullptr;
        std::uint32_t       interrupts_length = 0;
        bool                disabled      = false;
        bool                has_ranges    = false;
        std::uint32_t       ranges_length = 0;

        // --- Bus simple à traduction identité, s'il y en a un ouvert ---
        const char* bus_node   = nullptr;
        Device*     bus_device = nullptr;

        // --- Bilan ---
        std::size_t  skipped = 0;
        DeviceStatus status{};

        void Reset(const DT::Node& next) {
            node              = next.name;
            parent            = next.parent;
            depth             = next.depth;
            address_cells     = next.address_cells;
            size_cells        = next.size_cells;
            compatible        = nullptr;
            compatible_length = 0;
            reg               = nullptr;
            reg_length        = 0;
            interrupts        = nullptr;
            interrupts_length = 0;
            disabled          = false;
            has_ranges        = false;
            ranges_length     = 0;
        }

        void Record(DeviceError error) {
            if (status.IsOk()) {
                status = lib::Err(error);
            }
        }
    };

    /// La liste `compatible` brute contient-elle `entry` ?
    bool ListContains(const std::uint8_t* list, std::uint32_t length, lib::StringView entry) {
        std::uint32_t position = 0;
        while (position < length) {
            std::uint32_t size = 0;
            while (position + size < length && list[position + size] != 0) {
                ++size;
            }
            if (lib::StringView{reinterpret_cast<const char*>(list + position), size} == entry) {
                return true;
            }
            position += size + 1;
        }
        return false;
    }

    /// Longueur utile de la liste : le zéro final de la dernière chaîne est ôté.
    std::uint32_t TrimmedLength(const std::uint8_t* list, std::uint32_t length) {
        while (length != 0 && list[length - 1] == 0) {
            --length;
        }
        return length;
    }

    void DescribeRegisters(const Collector& collected, DeviceDescription& description) {
        // Un `reg` sans taille (`#size-cells = <0>`) désigne un numéro, pas une
        // plage : c'est le cas des processeurs, jamais d'un périphérique MMIO.
        // Au-delà de deux cellules, `ReadCells` ne sait pas lire.
        const std::uint32_t ac = collected.address_cells;
        const std::uint32_t sc = collected.size_cells;
        if (collected.reg == nullptr || ac == 0 || ac > 2 || sc == 0 || sc > 2) {
            return;
        }

        const std::uint32_t stride = (ac + sc) * 4;
        for (std::uint32_t offset = 0; offset + stride <= collected.reg_length; offset += stride) {
            const std::uint64_t base   = DT::ReadCells(collected.reg + offset, ac);
            const std::uint64_t length = DT::ReadCells(collected.reg + offset + ac * 4, sc);
            if (length == 0) {
                continue;
            }
            if (description.AddResource(Resource{ResourceKind::Memory, base, length}).IsError()) {
                break;
            }
        }
    }

    void DescribeInterrupts(const Collector& collected, DeviceDescription& description) {
        if (collected.interrupts == nullptr) {
            return;
        }
        std::size_t count = collected.interrupts_length / 4;
        if (count > MAX_INTERRUPT_CELLS) {
            count = MAX_INTERRUPT_CELLS;
        }
        for (std::size_t index = 0; index < count; ++index) {
            description.interrupts.cells[index] = DT::ReadBe32(collected.interrupts + index * 4);
        }
        description.interrupts.count = count;
    }

    /// Le nœud accumulé est complet : on le déclare, ou on dit pourquoi pas.
    void Flush(Collector& collected) {
        if (collected.node == nullptr || collected.compatible == nullptr || collected.disabled) {
            // Sans `compatible`, un nœud n'est pas un périphérique — `/cpus`,
            // `/memory`, `/chosen`. Désactivé, il n'est pas là.
            return;
        }

        Device* parent = nullptr;
        if (collected.depth == DT::CHILD_DEPTH) {
            parent = collected.root;
        } else if (collected.depth == DT::GRANDCHILD_DEPTH && collected.bus_node != nullptr &&
                   collected.parent == collected.bus_node) {
            parent = collected.bus_device;
        } else {
            ++collected.skipped;
            return;
        }

        DeviceDescription description{};
        description.name       = lib::StringView{collected.node};
        description.bus        = BusKind::Platform;
        description.parent     = parent;
        description.compatible = lib::StringView{
            reinterpret_cast<const char*>(collected.compatible),
            TrimmedLength(collected.compatible, collected.compatible_length)};
        DescribeRegisters(collected, description);
        DescribeInterrupts(collected, description);

        const auto added = collected.manager->AddDevice(description);
        if (added.IsError()) {
            // Un nom trop long ou une liste `compatible` trop grande : le nœud
            // est écarté, pas tronqué — un nom coupé pourrait en valoir un autre.
            if (added.Error() == DeviceError::InvalidArgument) {
                ++collected.skipped;
            } else {
                collected.Record(added.Error());
            }
            return;
        }

        // Un `simple-bus` à `ranges` vide traduit à l'identité : ses enfants
        // portent des adresses physiques, et peuvent être déclarés.
        const bool identity_bus =
            collected.depth == DT::CHILD_DEPTH && collected.has_ranges && collected.ranges_length == 0 &&
            ListContains(collected.compatible, collected.compatible_length, "simple-bus");
        if (identity_bus) {
            collected.bus_node   = collected.node;
            collected.bus_device = added.Value();
        }
    }

    void Visit(const DT::Node& node, const DT::Property& property, void* user) {
        auto& collected = *static_cast<Collector*>(user);

        if (node.name != collected.node) {
            Flush(collected);
            collected.Reset(node);
        }

        if (DT::PropertyNameIs(property, "compatible")) {
            collected.compatible        = property.value;
            collected.compatible_length = property.length;
        } else if (DT::PropertyNameIs(property, "reg")) {
            collected.reg        = property.value;
            collected.reg_length = property.length;
        } else if (DT::PropertyNameIs(property, "interrupts")) {
            collected.interrupts        = property.value;
            collected.interrupts_length = property.length;
        } else if (DT::PropertyNameIs(property, "status")) {
            collected.disabled = !DT::PropertyValueIs(property, "okay") &&
                                 !DT::PropertyValueIs(property, "ok");
        } else if (DT::PropertyNameIs(property, "ranges")) {
            collected.has_ranges    = true;
            collected.ranges_length = property.length;
        }
    }

} /* namespace */

DeviceStatus PlatformBus::Scan(DriverManager& manager, Device& root) {
    const std::uint64_t physical = HAL::GetBootInfo().platform_blob;
    if (physical == 0) {
        return lib::Err(DeviceError::NotPresent);
    }

    // Le blob est relu après la bascule sur l'espace du noyau : on l'atteint
    // par la projection directe, et non plus à son adresse physique.
    const auto blob = reinterpret_cast<std::uintptr_t>(
        memory::DirectPointer<const void>(memory::PhysicalAddress{physical}));
    if (DT::BlobSize(blob) == 0) {
        // Sur x86_64, `platform_blob` désigne les informations Multiboot2 :
        // pas de magic, pas de Device Tree, pas de bus de plateforme.
        return lib::Err(DeviceError::NotPresent);
    }

    Collector collected{};
    collected.manager = &manager;
    collected.root    = &root;

    const bool parsed = DT::Parse(blob, &Visit, &collected);
    Flush(collected);

    m_skipped = collected.skipped;
    if (!parsed) {
        collected.Record(DeviceError::HardwareError);
    }
    return collected.status;
}

} // namespace aura::kernel::dev
