#include "dev/virtio/pci_transport.hpp"

#include "dev/drivers/pci_host.hpp"
#include "dev/manager.hpp"
#include "memory/dma/dma_allocator.hpp"
#include "memory/dma/iommu.hpp"

namespace aura::kernel::dev::virtio {

namespace {

    // --- Identifiants (§4.1.2) ---
    constexpr std::uint16_t TRANSITIONAL_FIRST = 0x1000;
    constexpr std::uint16_t TRANSITIONAL_LAST  = 0x103F;
    constexpr std::uint16_t MODERN_FIRST       = 0x1040;
    constexpr std::uint16_t MODERN_LAST        = 0x107F;

    // --- Capacités PCI ---
    constexpr std::uint16_t STATUS_CAPABILITIES = 1u << 4;
    constexpr std::uint8_t  CAPABILITY_VENDOR   = 0x09;
    /// Garde-fou : une liste chaînée qui boucle ferait tourner l'amorçage sans fin.
    constexpr unsigned MAX_CAPABILITIES = 48;

    // Types de zone (§4.1.4).
    constexpr std::uint8_t CFG_COMMON = 1;
    constexpr std::uint8_t CFG_NOTIFY = 2;
    constexpr std::uint8_t CFG_DEVICE = 4;

    // Champs d'une capacité virtio, depuis son début.
    constexpr std::uint16_t CAP_TYPE       = 3;
    constexpr std::uint16_t CAP_BAR        = 4;
    constexpr std::uint16_t CAP_OFFSET     = 8;
    constexpr std::uint16_t CAP_LENGTH     = 12;
    constexpr std::uint16_t CAP_MULTIPLIER = 16;

    // --- Configuration commune (§4.1.4.3) ---
    constexpr std::uint32_t DEVICE_FEATURE_SELECT = 0;
    constexpr std::uint32_t DEVICE_FEATURE        = 4;
    constexpr std::uint32_t DRIVER_FEATURE_SELECT = 8;
    constexpr std::uint32_t DRIVER_FEATURE        = 12;
    constexpr std::uint32_t DEVICE_STATUS         = 20;
    constexpr std::uint32_t CONFIG_GENERATION     = 21;
    constexpr std::uint32_t QUEUE_SELECT          = 22;
    constexpr std::uint32_t QUEUE_SIZE            = 24;
    constexpr std::uint32_t QUEUE_ENABLE          = 28;
    constexpr std::uint32_t QUEUE_NOTIFY_OFF      = 30;
    constexpr std::uint32_t QUEUE_DESC            = 32;
    constexpr std::uint32_t QUEUE_DRIVER          = 40;
    constexpr std::uint32_t QUEUE_DEVICE          = 48;
    constexpr std::uint64_t COMMON_MINIMUM        = 56;

    /// Une zone annoncée par une capacité.
    struct Area {
        bool          found  = false;
        std::uint8_t  bar    = 0;
        std::uint32_t offset = 0;
        std::uint32_t length = 0;
    };

    [[nodiscard]] memory::IommuDevice IommuIdentity(const pci::PciDevice& function) {
        return memory::IommuDevice{function.Stream(), 0,
                                   static_cast<std::uint16_t>(function.address.Bdf())};
    }

    void Write64(const memory::MmioRegion& region, std::uint32_t offset, std::uint64_t value) {
        // Deux écritures de 32 bits : la spécification ne garantit pas qu'un
        // accès de 64 bits soit accepté par tous les ponts.
        region.At<std::uint32_t>(offset).Write(static_cast<std::uint32_t>(value));
        region.At<std::uint32_t>(offset + 4).Write(static_cast<std::uint32_t>(value >> 32));
    }

} /* namespace */

DeviceResult<lib::Box<PciTransport>> PciTransport::Create(Device& device) {
    const pci::PciDevice* function = PciFunction(device);
    if (function == nullptr) {
        return lib::Err(DeviceError::NotSupported);
    }

    const std::uint16_t id = function->device;
    std::uint32_t       type = 0;
    if (id >= MODERN_FIRST && id <= MODERN_LAST) {
        type = static_cast<std::uint32_t>(id - MODERN_FIRST);
    } else if (id >= TRANSITIONAL_FIRST && id <= TRANSITIONAL_LAST) {
        // Une fonction transitionnelle porte son type dans l'identifiant de sous-système.
        type = function->subsystem;
    } else {
        // Même constructeur, autre chose que virtio : pas pour nous.
        return lib::Err(DeviceError::NotSupported);
    }

    const auto bus = pci::Pci();
    if (bus.IsNone()) {
        return lib::Err(DeviceError::NotPresent);
    }
    const pci::ConfigSpace* config = bus.Value()->ConfigFor(function->address);
    if (config == nullptr) {
        return lib::Err(DeviceError::NotPresent);
    }

    auto transport = lib::Box<PciTransport>::TryMake(device, *function);
    if (transport.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }
    PciTransport& self = *transport.Value();
    self.m_device_id   = type;

    // Le décodage mémoire doit être ouvert pour atteindre les BAR. Le firmware
    // le fait d'ordinaire ; on ne s'y fie pas.
    const auto command = config->Read16(function->address, pci::Register::COMMAND);
    if (command.IsNone()) {
        return lib::Err(DeviceError::HardwareError);
    }
    (void)config->Write16(function->address, pci::Register::COMMAND,
                          static_cast<std::uint16_t>(command.Value() | pci::Command::MEMORY_SPACE));

    const auto mapped = self.MapCapabilities(*config);
    if (mapped.IsError()) {
        return lib::Err(mapped.Error());
    }

    const auto declared = DeclareDevice(device, self);
    if (declared.IsError()) {
        return lib::Err(declared.Error());
    }
    return lib::Ok(std::move(transport.Value()));
}

PciTransport::~PciTransport() {
    (void)Devices().RemoveChildren(*m_device);
    DisableDma();
}

DeviceStatus PciTransport::MapCapabilities(const pci::ConfigSpace& config) {
    const pci::PciAddress address = m_function->address;

    const auto status = config.Read16(address, pci::Register::STATUS);
    if (status.IsNone() || (status.Value() & STATUS_CAPABILITIES) == 0) {
        return lib::Err(DeviceError::NotSupported);
    }

    Area common{};
    Area notify{};
    Area specific{};

    const auto first = config.Read8(address, pci::Register::CAPABILITIES);
    auto       cursor = static_cast<std::uint16_t>(first.IsSome() ? (first.Value() & 0xFC) : 0);

    for (unsigned visited = 0; cursor != 0 && visited < MAX_CAPABILITIES; ++visited) {
        const auto id   = config.Read8(address, cursor);
        const auto next = config.Read8(address, static_cast<std::uint16_t>(cursor + 1));
        if (id.IsNone() || next.IsNone()) {
            break;
        }

        if (id.Value() == CAPABILITY_VENDOR) {
            const auto kind   = config.Read8(address, static_cast<std::uint16_t>(cursor + CAP_TYPE));
            const auto bar    = config.Read8(address, static_cast<std::uint16_t>(cursor + CAP_BAR));
            const auto offset = config.Read32(address, static_cast<std::uint16_t>(cursor + CAP_OFFSET));
            const auto length = config.Read32(address, static_cast<std::uint16_t>(cursor + CAP_LENGTH));

            if (kind.IsSome() && bar.IsSome() && offset.IsSome() && length.IsSome()) {
                const Area area{true, bar.Value(), offset.Value(), length.Value()};
                // La première capacité de chaque type est la préférée (§4.1.4).
                if (kind.Value() == CFG_COMMON && !common.found) {
                    common = area;
                } else if (kind.Value() == CFG_NOTIFY && !notify.found) {
                    const auto multiplier =
                        config.Read32(address, static_cast<std::uint16_t>(cursor + CAP_MULTIPLIER));
                    if (multiplier.IsSome()) {
                        notify              = area;
                        m_notify_multiplier = multiplier.Value();
                    }
                } else if (kind.Value() == CFG_DEVICE && !specific.found) {
                    specific = area;
                }
            }
        }
        cursor = static_cast<std::uint16_t>(next.Value() & 0xFC);
    }

    if (!common.found || !notify.found || common.length < COMMON_MINIMUM) {
        // Pas de capacités modernes : fonction legacy seule.
        return lib::Err(DeviceError::NotSupported);
    }

    const auto map = [this](const Area& area, memory::MmioRegion& out,
                            const char* label) -> DeviceStatus {
        if (area.bar >= pci::MAX_BARS || area.length == 0) {
            return lib::Err(DeviceError::InvalidArgument);
        }
        const pci::PciBar& bar = m_function->bars[area.bar];
        // Un BAR non placé par le firmware (base nulle) ne peut pas être
        // projeté : l'attribution des BAR n'existe pas encore.
        if (!bar.IsMemory() || bar.base == 0 ||
            static_cast<std::uint64_t>(area.offset) + area.length > bar.size) {
            return lib::Err(DeviceError::NotSupported);
        }
        auto region = memory::MapDevice(memory::PhysicalAddress{bar.base + area.offset},
                                        area.length, label);
        if (region.IsError()) {
            return lib::Err(DeviceError::NoMemory);
        }
        out = std::move(region.Value());
        return {};
    };

    auto status_common = map(common, m_common, "virtio-common");
    if (status_common.IsError()) {
        return status_common;
    }
    auto status_notify = map(notify, m_notify, "virtio-notify");
    if (status_notify.IsError()) {
        return status_notify;
    }
    if (specific.found) {
        auto status_specific = map(specific, m_device_config, "virtio-config");
        if (status_specific.IsError()) {
            return status_specific;
        }
    }
    return {};
}

std::uint8_t PciTransport::ReadStatus() {
    return m_common.At<std::uint8_t>(DEVICE_STATUS).Read();
}

void PciTransport::WriteStatus(std::uint8_t status) {
    m_common.At<std::uint8_t>(DEVICE_STATUS).Write(status);
    m_common.Barrier();
}

std::uint64_t PciTransport::DeviceFeatures() {
    m_common.At<std::uint32_t>(DEVICE_FEATURE_SELECT).Write(0);
    const std::uint64_t low = m_common.At<std::uint32_t>(DEVICE_FEATURE).Read();
    m_common.At<std::uint32_t>(DEVICE_FEATURE_SELECT).Write(1);
    const std::uint64_t high = m_common.At<std::uint32_t>(DEVICE_FEATURE).Read();
    return low | (high << 32);
}

void PciTransport::WriteDriverFeatures(std::uint64_t features) {
    m_common.At<std::uint32_t>(DRIVER_FEATURE_SELECT).Write(0);
    m_common.At<std::uint32_t>(DRIVER_FEATURE).Write(static_cast<std::uint32_t>(features));
    m_common.At<std::uint32_t>(DRIVER_FEATURE_SELECT).Write(1);
    m_common.At<std::uint32_t>(DRIVER_FEATURE).Write(static_cast<std::uint32_t>(features >> 32));
    m_common.Barrier();
}

std::uint16_t PciTransport::QueueMaxSize(std::uint16_t index) {
    m_common.At<std::uint16_t>(QUEUE_SELECT).Write(index);
    if (m_common.At<std::uint16_t>(QUEUE_ENABLE).Read() != 0) {
        return 0;
    }
    return m_common.At<std::uint16_t>(QUEUE_SIZE).Read();
}

DeviceStatus PciTransport::EnableQueue(std::uint16_t index, std::uint16_t size,
                                       memory::DeviceAddress descriptors,
                                       memory::DeviceAddress driver_area,
                                       memory::DeviceAddress device_area) {
    m_common.At<std::uint16_t>(QUEUE_SELECT).Write(index);
    m_common.At<std::uint16_t>(QUEUE_SIZE).Write(size);
    Write64(m_common, QUEUE_DESC, descriptors.Value());
    Write64(m_common, QUEUE_DRIVER, driver_area.Value());
    Write64(m_common, QUEUE_DEVICE, device_area.Value());

    // La zone de notification de cette file se déduit de son décalage ; il
    // doit tomber dans la zone projetée, sans quoi la notification écrirait
    // ailleurs.
    const std::uint64_t notify_offset =
        static_cast<std::uint64_t>(m_common.At<std::uint16_t>(QUEUE_NOTIFY_OFF).Read()) *
        m_notify_multiplier;
    if (notify_offset + sizeof(std::uint16_t) > m_notify.Bytes()) {
        return lib::Err(DeviceError::HardwareError);
    }

    m_common.At<std::uint16_t>(QUEUE_ENABLE).Write(1);
    m_common.Barrier();
    return {};
}

void PciTransport::Notify(std::uint16_t index) {
    // Le décalage est relu sous la sélection de la file : il ne change pas une
    // fois la file en service, et le retenir coûterait un tableau par file.
    m_common.At<std::uint16_t>(QUEUE_SELECT).Write(index);
    const std::uint64_t offset =
        static_cast<std::uint64_t>(m_common.At<std::uint16_t>(QUEUE_NOTIFY_OFF).Read()) *
        m_notify_multiplier;
    m_notify.At<std::uint16_t>(offset).Write(index);
    m_notify.Barrier();
}

std::uint32_t PciTransport::ReadConfig32(std::uint32_t offset) {
    if (!m_device_config.IsValid() || offset + 4 > m_device_config.Bytes()) {
        return 0;
    }
    return m_device_config.At<std::uint32_t>(offset).Read();
}

std::uint8_t PciTransport::ReadConfig8(std::uint32_t offset) {
    if (!m_device_config.IsValid() || offset + 1 > m_device_config.Bytes()) {
        return 0;
    }
    return m_device_config.At<std::uint8_t>(offset).Read();
}

void PciTransport::WriteConfig32(std::uint32_t offset, std::uint32_t value) {
    if (!m_device_config.IsValid() || offset + 4 > m_device_config.Bytes()) {
        return;
    }
    m_device_config.At<std::uint32_t>(offset).Write(value);
    m_device_config.Barrier();
}

void PciTransport::WriteConfig8(std::uint32_t offset, std::uint8_t value) {
    if (!m_device_config.IsValid() || offset + 1 > m_device_config.Bytes()) {
        return;
    }
    m_device_config.At<std::uint8_t>(offset).Write(value);
    m_device_config.Barrier();
}

std::uint32_t PciTransport::ConfigGeneration() {
    return m_common.At<std::uint8_t>(CONFIG_GENERATION).Read();
}

DeviceStatus PciTransport::EnableDma() {
    const auto bus = pci::Pci();
    if (bus.IsNone()) {
        return lib::Err(DeviceError::NotPresent);
    }

    // Rattaché avant de pouvoir émettre : dans l'ordre inverse, un premier
    // accès pourrait partir sans traduction.
    memory::IommuDomain* domain = memory::Dma().KernelDomain();
    if (memory::Iommu().IsPresent() && domain != nullptr) {
        if (memory::Iommu().Attach(*domain, IommuIdentity(*m_function)).IsError()) {
            return lib::Err(DeviceError::HardwareError);
        }
        m_attached_to_iommu = true;
    }

    if (bus.Value()->EnableBusMaster(*m_function).IsError()) {
        DisableDma();
        return lib::Err(DeviceError::HardwareError);
    }
    return {};
}

void PciTransport::DisableDma() {
    const auto bus = pci::Pci();
    if (bus.IsSome()) {
        const pci::ConfigSpace* config = bus.Value()->ConfigFor(m_function->address);
        const auto command = (config != nullptr)
                                 ? config->Read16(m_function->address, pci::Register::COMMAND)
                                 : lib::Option<std::uint16_t>{lib::NONE};
        if (command.IsSome()) {
            (void)config->Write16(m_function->address, pci::Register::COMMAND,
                                  static_cast<std::uint16_t>(command.Value() & ~pci::Command::BUS_MASTER));
        }
    }

    memory::IommuDomain* domain = memory::Dma().KernelDomain();
    if (m_attached_to_iommu && domain != nullptr) {
        (void)memory::Iommu().Detach(*domain, IommuIdentity(*m_function));
    }
    m_attached_to_iommu = false;
}

} // namespace aura::kernel::dev::virtio
