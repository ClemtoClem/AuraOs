/**
 * @file pci.cpp
 * @brief Énumération du bus et dimensionnement des fenêtres.
 *
 * La démarche est celle de tout système qui parle au PCI, parce que le matériel
 * n'en laisse pas d'autre : sonder chaque emplacement, reconnaître les ponts à
 * leur type d'en-tête et descendre derrière eux. Le dimensionnement des BAR
 * suit le protocole de la spécification — écrire des uns, relire ce que le
 * périphérique a bien voulu garder — avec la précaution que ce protocole exige
 * et qu'on oublie volontiers : couper le décodage pendant l'opération.
 */
#include "dev/pci/pci.hpp"

#include "hal/pci.hpp"

namespace kernel::pci {

namespace {

    PciBus g_pci;

    /// Bits bas d'un BAR : ils portent le type, jamais l'adresse.
    constexpr std::uint32_t BAR_IO_SPACE     = 1u << 0;
    constexpr std::uint32_t BAR_TYPE_MASK    = 0x6u;
    constexpr std::uint32_t BAR_TYPE_64BIT   = 0x4u;
    constexpr std::uint32_t BAR_PREFETCHABLE = 1u << 3;

    constexpr std::uint32_t BAR_MEMORY_MASK = ~0xFu;
    constexpr std::uint32_t BAR_IO_MASK     = ~0x3u;

    /**
     * @brief Déduit la longueur d'une fenêtre de ce que le périphérique a gardé.
     *
     * Après l'écriture de uns partout, les bits que le périphérique ne décode
     * pas sont restés à zéro. Le **plus bas bit resté à un** donne donc la
     * granularité de décodage, c'est-à-dire la taille de la fenêtre.
     *
     * `value & ~(value - 1)` isole ce bit. Un BAR non implémenté relit zéro, et
     * rend donc zéro : c'est le cas normal, pas une anomalie.
     */
    [[nodiscard]] std::uint64_t DecodeSize(std::uint64_t masked) {
        if (masked == 0) {
            return 0;
        }
        return masked & ~(masked - 1);
    }

} /* namespace */

const char* Describe(BarKind kind) {
    switch (kind) {
    case BarKind::None:     return "-";
    case BarKind::Memory32: return "mem32";
    case BarKind::Memory64: return "mem64";
    case BarKind::PortIo:   return "io";
    }
    return "?";
}

// ============================================================================
// Bus déjà visités
// ============================================================================
bool PciBus::AlreadyVisited(std::uint16_t segment, std::uint8_t bus) const {
    if (segment >= MAX_SEGMENTS) {
        return true;
    }
    return (m_visited[segment][bus / 8] & (1u << (bus % 8))) != 0;
}

void PciBus::MarkVisited(std::uint16_t segment, std::uint8_t bus) {
    if (segment < MAX_SEGMENTS) {
        m_visited[segment][bus / 8] |= static_cast<std::uint8_t>(1u << (bus % 8));
    }
}

// ============================================================================
// Dimensionnement des BAR
// ============================================================================
std::uint8_t PciBus::SizeBar(const ConfigSpace& config, const PciDevice& device,
                             std::uint8_t index, PciBar& bar) {
    const std::uint16_t offset =
        static_cast<std::uint16_t>(Register::BAR0 + index * 4u);

    const auto original = config.Read32(device.address, offset);
    if (original.IsNone()) {
        return 1;
    }

    const std::uint32_t low = original.Unwrap();

    // Un BAR entièrement à un décrit un périphérique en panne, pas une fenêtre
    // de quatre gigaoctets. Le traiter comme une adresse ferait projeter
    // n'importe quoi.
    if (low == 0xFFFF'FFFFu) {
        return 1;
    }

    const bool is_io  = (low & BAR_IO_SPACE) != 0;
    const bool is_64  = !is_io && (low & BAR_TYPE_MASK) == BAR_TYPE_64BIT;
    const std::uint8_t consumed = is_64 ? 2 : 1;

    // La moitié haute se lit avant toute écriture : elle fait partie de
    // l'adresse programmée par le firmware.
    std::uint32_t high = 0;
    if (is_64) {
        const auto upper = config.Read32(
            device.address, static_cast<std::uint16_t>(offset + 4u));
        if (upper.IsNone()) {
            return consumed;
        }
        high = upper.Unwrap();
    }

    // --- Sondage ---
    //
    // Écrire des uns fait décoder au périphérique, le temps de deux accès, une
    // fenêtre qui n'est pas la sienne. Couper le décodage avant est la
    // précaution que la spécification impose et qu'on omet volontiers : sans
    // elle, un périphérique peut recouvrir la mémoire d'un autre, ou la RAM.
    const auto command = config.Read16(device.address, Register::COMMAND);
    const std::uint16_t original_command = command.IsSome() ? command.Unwrap() : 0;
    const bool was_decoding = (original_command & Command::DECODE) != 0;

    if (was_decoding) {
        (void)config.Write16(device.address, Register::COMMAND,
                             static_cast<std::uint16_t>(original_command &
                                                        ~Command::DECODE));
    }

    (void)config.Write32(device.address, offset, 0xFFFF'FFFFu);
    const auto probed_low = config.Read32(device.address, offset);
    (void)config.Write32(device.address, offset, low);

    std::uint32_t probed_high = 0;
    if (is_64) {
        const std::uint16_t upper_offset = static_cast<std::uint16_t>(offset + 4u);
        (void)config.Write32(device.address, upper_offset, 0xFFFF'FFFFu);
        const auto read_back = config.Read32(device.address, upper_offset);
        (void)config.Write32(device.address, upper_offset, high);
        probed_high = read_back.IsSome() ? read_back.Unwrap() : 0;
    }

    if (was_decoding) {
        (void)config.Write16(device.address, Register::COMMAND, original_command);
    }

    if (probed_low.IsNone()) {
        return consumed;
    }

    // --- Décodage ---
    const std::uint32_t address_mask = is_io ? BAR_IO_MASK : BAR_MEMORY_MASK;

    std::uint64_t base   = low & address_mask;
    std::uint64_t masked = probed_low.Unwrap() & address_mask;

    if (is_64) {
        base   |= static_cast<std::uint64_t>(high) << 32;
        masked |= static_cast<std::uint64_t>(probed_high) << 32;
    }

    const std::uint64_t size = DecodeSize(masked);
    if (size == 0) {
        bar = PciBar{};
        // BAR non implémenté : le cas le plus courant.
        return consumed;
    }

    bar.kind = is_io ? BarKind::PortIo
                     : (is_64 ? BarKind::Memory64 : BarKind::Memory32);
    bar.base         = base;
    bar.size         = size;
    bar.prefetchable = !is_io && (low & BAR_PREFETCHABLE) != 0;

    return consumed;
}

void PciBus::ReadBars(const ConfigSpace& config, PciDevice& device) {
    // Seul un en-tête de type 0 a six BAR. Un pont n'en a que deux, suivis de
    // ses fenêtres de translation : les lire comme des BAR donnerait des
    // fenêtres imaginaires.
    if (device.header_type != HeaderType::ENDPOINT) {
        return;
    }

    std::uint8_t index = 0;
    while (index < MAX_BARS) {
        index += SizeBar(config, device, index, device.bars[index]);
    }
}

// ============================================================================
// Sondage
// ============================================================================
const PciDevice* PciBus::Probe(const ConfigSpace& config, const PciAddress& address) {
    const auto vendor = config.Read16(address, Register::VENDOR_ID);
    if (vendor.IsNone() || vendor.Unwrap() == INVALID_VENDOR) {
        return nullptr;
    }

    ++m_seen;

    if (m_count >= MAX_DEVICES) {
        // Le compteur `m_seen` garde trace de ce qui a été vu : un écart avec
        // `m_count` dit que la machine est plus grande que le tableau, ce qui
        // vaut mieux que de la croire plus petite qu'elle n'est.
        return nullptr;
    }

    PciDevice& found = m_devices[m_count];
    found = PciDevice{};
    found.address = address;
    found.vendor  = vendor.Unwrap();

    const auto device_id = config.Read16(address, Register::DEVICE_ID);
    found.device = device_id.IsSome() ? device_id.Unwrap() : 0;

    const auto class_code = config.Read8(address, Register::CLASS_CODE);
    const auto subclass   = config.Read8(address, Register::SUBCLASS);
    const auto prog_if    = config.Read8(address, Register::PROG_INTERFACE);
    const auto revision   = config.Read8(address, Register::REVISION);

    found.class_code     = class_code.IsSome() ? class_code.Unwrap() : 0;
    found.subclass       = subclass.IsSome() ? subclass.Unwrap() : 0;
    found.prog_interface = prog_if.IsSome() ? prog_if.Unwrap() : 0;
    found.revision       = revision.IsSome() ? revision.Unwrap() : 0;

    const auto header = config.Read8(address, Register::HEADER_TYPE);
    const std::uint8_t raw = header.IsSome() ? header.Unwrap() : 0;
    found.header_type   = raw & HeaderType::MASK;
    found.multifunction = (raw & HeaderType::MULTIFUNCTION) != 0;

    if (found.header_type == HeaderType::ENDPOINT) {
        const auto sub_vendor = config.Read16(address, Register::SUBSYSTEM_VENDOR);
        const auto sub_id     = config.Read16(address, Register::SUBSYSTEM_ID);
        const auto pin        = config.Read8(address, Register::INTERRUPT_PIN);
        const auto line       = config.Read8(address, Register::INTERRUPT_LINE);

        found.subsystem_vendor = sub_vendor.IsSome() ? sub_vendor.Unwrap() : 0;
        found.subsystem        = sub_id.IsSome() ? sub_id.Unwrap() : 0;
        found.interrupt_pin    = pin.IsSome() ? pin.Unwrap() : 0;
        found.interrupt_line   = line.IsSome() ? line.Unwrap() : 0;
    } else if (found.header_type == HeaderType::BRIDGE) {
        const auto secondary   = config.Read8(address, Register::SECONDARY_BUS);
        const auto subordinate = config.Read8(address, Register::SUBORDINATE_BUS);

        found.secondary_bus   = secondary.IsSome() ? secondary.Unwrap() : 0;
        found.subordinate_bus = subordinate.IsSome() ? subordinate.Unwrap() : 0;
    }

    ReadBars(config, found);

    ++m_count;
    return &found;
}

void PciBus::ScanSlot(const ConfigSpace& config, std::uint8_t bus, std::uint8_t device,
                      std::uint8_t depth) {
    const PciAddress first{config.Segment(), bus, device, 0};

    const PciDevice* zero = Probe(config, first);
    if (zero == nullptr) {
        // La fonction zéro absente signifie l'emplacement vide : les sept
        // suivantes ne peuvent pas exister sans elle. C'est ce qui divise le
        // temps d'énumération par huit sur un bus creux.
        return;
    }

    const bool multifunction   = zero->multifunction;
    const bool is_bridge       = zero->IsBridge();
    const std::uint8_t secondary = zero->secondary_bus;
    const std::uint8_t subordinate = zero->subordinate_bus;

    if (multifunction) {
        for (std::uint8_t function = 1; function < MAX_FUNCTION; ++function) {
            const PciAddress address{config.Segment(), bus, device, function};
            const PciDevice* found = Probe(config, address);
            if (found == nullptr || !found->IsBridge()) {
                continue;
            }
            // Le pointeur est recopié tout de suite : un `Probe` ultérieur peut
            // faire grandir le tableau, et rien ne garantit qu'il reste valide.
            const std::uint8_t child_first = found->secondary_bus;
            const std::uint8_t child_last  = found->subordinate_bus;

            for (std::uint16_t child = child_first;
                 child <= child_last && child < 256; ++child) {
                ScanBus(config, static_cast<std::uint8_t>(child), depth + 1);
            }
        }
    }

    if (is_bridge) {
        for (std::uint16_t child = secondary; child <= subordinate && child < 256;
             ++child) {
            ScanBus(config, static_cast<std::uint8_t>(child), depth + 1);
        }
    }
}

void PciBus::ScanBus(const ConfigSpace& config, std::uint8_t bus, std::uint8_t depth) {
    // Deux garde-fous, et ils ne sont pas redondants : la profondeur borne la
    // récursion, la marque de visite empêche qu'un firmware déclarant un cycle
    // de ponts ne fasse tourner l'amorçage sans fin ni message.
    if (depth >= MAX_BRIDGE_DEPTH) {
        return;
    }
    if (bus < config.BusStart() || bus > config.BusEnd()) {
        return;
    }
    if (AlreadyVisited(config.Segment(), bus)) {
        return;
    }
    MarkVisited(config.Segment(), bus);

    for (std::uint8_t device = 0; device < MAX_DEVICE; ++device) {
        ScanSlot(config, bus, device, depth);
    }
}

// ============================================================================
// Mise en service
// ============================================================================
memory::MemoryStatus PciBus::Initialise() {
    if (m_ready) {
        return lib::Err(memory::MemoryError::InvalidState);
    }

    m_segments = 0;
    m_count    = 0;
    m_seen     = 0;

    const std::size_t declared = HAL::Pci::HostBridgeCount();

    for (std::size_t index = 0; index < declared && m_segments < MAX_SEGMENTS; ++index) {
        const HAL::Pci::HostBridge bridge = HAL::Pci::HostBridgeAt(index);

        const auto status = m_config[m_segments].Initialise(
            bridge.segment, bridge.bus_start, bridge.bus_end,
            memory::PhysicalAddress{bridge.ecam_base}, bridge.ecam_size);

        if (status.IsOk()) {
            ++m_segments;
        }
    }

    // Aucun pont déclaré, mais les ports existent : c'est la machine QEMU par
    // défaut, dont le pont hôte i440FX n'a pas de MCFG. Sans ce recours, elle
    // n'aurait aucun périphérique visible alors qu'elle en a.
    if (m_segments == 0 && HAL::Pci::HasPortAccess()) {
        const auto status = m_config[0].Initialise(0, 0, 255,
                                                   memory::PhysicalAddress{}, 0);
        if (status.IsOk()) {
            m_segments = 1;
        }
    }

    if (m_segments == 0) {
        return lib::Err(memory::MemoryError::NotPresent);
    }

    for (std::size_t index = 0; index < m_segments; ++index) {
        ScanBus(m_config[index], m_config[index].BusStart(), 0);
    }

    m_ready = true;
    return {};
}

// ============================================================================
// Recherche
// ============================================================================
lib::Option<const PciDevice*> PciBus::Find(const PciAddress& address) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_devices[index].address == address) {
            return lib::Some(&m_devices[index]);
        }
    }
    return lib::NONE;
}

lib::Option<const PciDevice*> PciBus::FindByClass(std::uint8_t class_code,
                                                  std::uint8_t subclass) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_devices[index].class_code == class_code &&
            m_devices[index].subclass == subclass) {
            return lib::Some(&m_devices[index]);
        }
    }
    return lib::NONE;
}

const ConfigSpace* PciBus::ConfigFor(const PciAddress& address) const {
    for (std::size_t index = 0; index < m_segments; ++index) {
        if (m_config[index].Covers(address)) {
            return &m_config[index];
        }
    }
    return nullptr;
}

// ============================================================================
// Manipulation
// ============================================================================
lib::Option<std::uint16_t> PciBus::ReadCommand(const PciDevice& device) const {
    const ConfigSpace* config = ConfigFor(device.address);
    if (config == nullptr) {
        return lib::NONE;
    }
    return config->Read16(device.address, Register::COMMAND);
}

memory::MemoryStatus PciBus::EnableBusMaster(const PciDevice& device) const {
    const ConfigSpace* config = ConfigFor(device.address);
    if (config == nullptr) {
        return lib::Err(memory::MemoryError::InvalidDevice);
    }

    const auto command = config->Read16(device.address, Register::COMMAND);
    if (command.IsNone()) {
        return lib::Err(memory::MemoryError::HardwareError);
    }

    return config->Write16(
        device.address, Register::COMMAND,
        static_cast<std::uint16_t>(command.Unwrap() | Command::BUS_MASTER));
}

memory::MemoryStatus PciBus::Quiesce(const PciDevice& device) const {
    const ConfigSpace* config = ConfigFor(device.address);
    if (config == nullptr) {
        return lib::Err(memory::MemoryError::InvalidDevice);
    }

    const auto command = config->Read16(device.address, Register::COMMAND);
    if (command.IsNone()) {
        return lib::Err(memory::MemoryError::HardwareError);
    }

    const std::uint16_t quiet = static_cast<std::uint16_t>(
        command.Unwrap() & ~(Command::DECODE | Command::BUS_MASTER));

    return config->Write16(device.address, Register::COMMAND, quiet);
}

PciBus& Pci() {
    return g_pci;
}

memory::MemoryStatus InitialisePci() {
    return g_pci.Initialise();
}

} /* namespace kernel::pci */