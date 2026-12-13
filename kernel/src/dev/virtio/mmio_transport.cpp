#include "dev/virtio/mmio_transport.hpp"

#include "dev/manager.hpp"

namespace aura::kernel::dev::virtio {

namespace {

    // Registres (virtio 1.2, §4.2.2). Tous sur 32 bits, petit-boutistes.
    constexpr std::uint32_t MAGIC               = 0x000;
    constexpr std::uint32_t VERSION             = 0x004;
    constexpr std::uint32_t DEVICE_ID           = 0x008;
    constexpr std::uint32_t DEVICE_FEATURES     = 0x010;
    constexpr std::uint32_t DEVICE_FEATURES_SEL = 0x014;
    constexpr std::uint32_t DRIVER_FEATURES     = 0x020;
    constexpr std::uint32_t DRIVER_FEATURES_SEL = 0x024;
    constexpr std::uint32_t QUEUE_SEL           = 0x030;
    constexpr std::uint32_t QUEUE_NUM_MAX       = 0x034;
    constexpr std::uint32_t QUEUE_NUM           = 0x038;
    constexpr std::uint32_t QUEUE_READY         = 0x044;
    constexpr std::uint32_t QUEUE_NOTIFY        = 0x050;
    constexpr std::uint32_t STATUS              = 0x070;
    constexpr std::uint32_t QUEUE_DESC_LOW      = 0x080;
    constexpr std::uint32_t QUEUE_DESC_HIGH     = 0x084;
    constexpr std::uint32_t QUEUE_DRIVER_LOW    = 0x090;
    constexpr std::uint32_t QUEUE_DRIVER_HIGH   = 0x094;
    constexpr std::uint32_t QUEUE_DEVICE_LOW    = 0x0A0;
    constexpr std::uint32_t QUEUE_DEVICE_HIGH   = 0x0A4;
    constexpr std::uint32_t CONFIG_GENERATION   = 0x0FC;
    constexpr std::uint32_t CONFIG              = 0x100;

    /// « virt » en petit-boutiste.
    constexpr std::uint32_t MAGIC_VALUE    = 0x7472'6976;
    constexpr std::uint32_t MODERN_VERSION = 2;

    /// Taille minimale de la fenêtre : registres, puis configuration.
    constexpr std::uint64_t MINIMUM_WINDOW = 0x200;

    [[nodiscard]] std::uint32_t Low(memory::DeviceAddress address) {
        return static_cast<std::uint32_t>(address.Value());
    }

    [[nodiscard]] std::uint32_t High(memory::DeviceAddress address) {
        return static_cast<std::uint32_t>(address.Value() >> 32);
    }

} /* namespace */

DeviceResult<lib::Box<MmioTransport>> MmioTransport::Create(Device& device) {
    const auto window = device.FindResource(ResourceKind::Memory);
    if (window.IsNone() || window.Value().length < MINIMUM_WINDOW) {
        return lib::Err(DeviceError::InvalidArgument);
    }

    auto transport = lib::Box<MmioTransport>::TryMake(device);
    if (transport.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }
    MmioTransport& self = *transport.Value();

    auto registers = memory::MapDevice(memory::PhysicalAddress{window.Value().base},
                                       window.Value().length, "virtio-mmio");
    if (registers.IsError()) {
        return lib::Err(DeviceError::NoMemory);
    }
    self.m_registers = std::move(registers.Value());

    if (self.Read32(MAGIC) != MAGIC_VALUE) {
        return lib::Err(DeviceError::NotSupported);
    }
    if (self.Read32(VERSION) != MODERN_VERSION) {
        // Interface legacy : voir l'en-tête de `virtio.hpp`.
        return lib::Err(DeviceError::NotSupported);
    }

    self.m_device_id = self.Read32(DEVICE_ID);
    if (self.m_device_id == DeviceType::NONE) {
        // Emplacement vide : le cas de presque toutes les fenêtres.
        return lib::Err(DeviceError::NotPresent);
    }

    const auto declared = DeclareDevice(device, self);
    if (declared.IsError()) {
        return lib::Err(declared.Error());
    }
    return lib::Ok(std::move(transport.Value()));
}

MmioTransport::~MmioTransport() {
    // Le périphérique déclaré désigne ce transport : il part d'abord, et son
    // pilote avec lui — qui réinitialise le périphérique en se détachant.
    (void)Devices().RemoveChildren(*m_device);
}

std::uint32_t MmioTransport::Read32(std::uint32_t offset) const {
    return m_registers.At<std::uint32_t>(offset).Read();
}

void MmioTransport::Write32(std::uint32_t offset, std::uint32_t value) const {
    m_registers.At<std::uint32_t>(offset).Write(value);
    m_registers.Barrier();
}

std::uint8_t MmioTransport::ReadStatus() {
    return static_cast<std::uint8_t>(Read32(STATUS));
}

void MmioTransport::WriteStatus(std::uint8_t status) {
    Write32(STATUS, status);
}

std::uint64_t MmioTransport::DeviceFeatures() {
    Write32(DEVICE_FEATURES_SEL, 0);
    const std::uint64_t low = Read32(DEVICE_FEATURES);
    Write32(DEVICE_FEATURES_SEL, 1);
    const std::uint64_t high = Read32(DEVICE_FEATURES);
    return low | (high << 32);
}

void MmioTransport::WriteDriverFeatures(std::uint64_t features) {
    Write32(DRIVER_FEATURES_SEL, 0);
    Write32(DRIVER_FEATURES, static_cast<std::uint32_t>(features));
    Write32(DRIVER_FEATURES_SEL, 1);
    Write32(DRIVER_FEATURES, static_cast<std::uint32_t>(features >> 32));
}

std::uint16_t MmioTransport::QueueMaxSize(std::uint16_t index) {
    Write32(QUEUE_SEL, index);
    // Une file déjà prête appartient à quelqu'un : ne pas la redéclarer.
    if (Read32(QUEUE_READY) != 0) {
        return 0;
    }
    const std::uint32_t maximum = Read32(QUEUE_NUM_MAX);
    return static_cast<std::uint16_t>(maximum > 0xFFFF ? 0xFFFF : maximum);
}

DeviceStatus MmioTransport::EnableQueue(std::uint16_t index, std::uint16_t size,
                                        memory::DeviceAddress descriptors,
                                        memory::DeviceAddress driver_area,
                                        memory::DeviceAddress device_area) {
    Write32(QUEUE_SEL, index);
    Write32(QUEUE_NUM, size);
    Write32(QUEUE_DESC_LOW, Low(descriptors));
    Write32(QUEUE_DESC_HIGH, High(descriptors));
    Write32(QUEUE_DRIVER_LOW, Low(driver_area));
    Write32(QUEUE_DRIVER_HIGH, High(driver_area));
    Write32(QUEUE_DEVICE_LOW, Low(device_area));
    Write32(QUEUE_DEVICE_HIGH, High(device_area));
    Write32(QUEUE_READY, 1);
    return (Read32(QUEUE_READY) == 1) ? DeviceStatus{} : DeviceStatus{lib::Err(DeviceError::HardwareError)};
}

void MmioTransport::Notify(std::uint16_t index) {
    Write32(QUEUE_NOTIFY, index);
}

std::uint32_t MmioTransport::ReadConfig32(std::uint32_t offset) {
    return Read32(CONFIG + offset);
}

std::uint8_t MmioTransport::ReadConfig8(std::uint32_t offset) {
    return m_registers.At<std::uint8_t>(CONFIG + offset).Read();
}

void MmioTransport::WriteConfig32(std::uint32_t offset, std::uint32_t value) {
    Write32(CONFIG + offset, value);
}

void MmioTransport::WriteConfig8(std::uint32_t offset, std::uint8_t value) {
    m_registers.At<std::uint8_t>(CONFIG + offset).Write(value);
    m_registers.Barrier();
}

std::uint32_t MmioTransport::ConfigGeneration() {
    return Read32(CONFIG_GENERATION);
}

} // namespace aura::kernel::dev::virtio
