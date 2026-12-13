#include "dev/drivers/pci_host.hpp"

#include "dev/manager.hpp"
#include "lib/text.hpp"

namespace aura::kernel::dev {

namespace {

    /// Le pont lié, s'il y en a un. Un pointeur nu, et non l'objet : sa durée
    /// de vie est celle de la liaison, que l'instance gère elle-même.
    PciHostBridge* g_host = nullptr;

    /// Un pont PCI-PCI déjà déclaré, pour retrouver le parent de ce qui est derrière lui.
    struct DeclaredBridge {
        const pci::PciDevice* function = nullptr;
        Device*               device   = nullptr;
    };

    /// `pci:SSSS:BB:DD.F`, la forme que lui donne Linux, préfixe de bus en plus.
    lib::BasicString<MAX_DEVICE_NAME> NameOf(const pci::PciAddress& address) {
        lib::BasicString<MAX_DEVICE_NAME> name;
        name.Append("pci:")
            .AppendHex(address.Segment(), 4)
            .Append(':')
            .AppendHex(address.Bus(), 2)
            .Append(':')
            .AppendHex(address.Device(), 2)
            .Append('.')
            .AppendHex(address.Function(), 1);
        return name;
    }

    void DescribeResources(const pci::PciDevice& function, DeviceDescription& description) {
        for (const pci::PciBar& bar : function.bars) {
            if (!bar.IsValid()) {
                continue;
            }
            if (bar.IsMemory() && bar.base == 0) {
                // Non placé par le firmware : voir l'en-tête.
                continue;
            }
            const ResourceKind kind = bar.IsMemory() ? ResourceKind::Memory : ResourceKind::Port;
            // Une fonction n'a que six BAR : il reste la place de la ligne
            // d'interruption dans les huit ressources d'un `Device`.
            (void)description.AddResource(Resource{kind, bar.base, bar.size});
        }

        // La ligne n'a de sens que si une broche est câblée et que le firmware
        // l'a programmée : 0 et 0xFF signifient « rien » ou « inconnu ».
        if (function.interrupt_pin != 0 && function.interrupt_line != 0 &&
            function.interrupt_line != 0xFF) {
            (void)description.AddResource(Resource{ResourceKind::Interrupt, function.interrupt_line, 1});
        }
    }

    [[nodiscard]] DeviceError FromMemoryError(memory::MemoryError error) {
        switch (error) {
        case memory::MemoryError::NotPresent:  return DeviceError::NotPresent;
        case memory::MemoryError::OutOfMemory: return DeviceError::NoMemory;
        default:                               return DeviceError::HardwareError;
        }
    }

} /* namespace */

DeviceResult<lib::Box<PciHostBridge>> PciHostBridge::Create(Device& device) {
    if (g_host != nullptr) {
        // `pci::Pci()` ne sait désigner qu'un énumérateur.
        return lib::Err(DeviceError::Busy);
    }

    auto host = lib::Box<PciHostBridge>::TryMake(device);
    if (host.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }

    const auto enumerated = host.Value()->m_bus.Initialise();
    if (enumerated.IsError()) {
        // Le `Box` détruit l'instance en sortant, et avec elle les fenêtres
        // déjà projetées.
        return lib::Err(FromMemoryError(enumerated.Error()));
    }

    g_host                     = host.Value().Get();
    host.Value()->m_registered = true;
    host.Value()->DeclareFunctions();
    return lib::Ok(std::move(host.Value()));
}

PciHostBridge::~PciHostBridge() {
    // Les fonctions d'abord : leur `bus_data` désigne le tableau de
    // l'énumérateur, qui est détruit juste après ce corps.
    RemoveFunctions();
    if (m_registered) {
        g_host = nullptr;
    }
}

void PciHostBridge::DeclareFunctions() {
    DriverManager& manager = Devices();

    DeclaredBridge bridges[pci::MAX_DEVICES]{};
    std::size_t    bridge_count = 0;

    // L'énumération est en profondeur d'abord : un pont est toujours rangé
    // avant les fonctions qui se trouvent derrière lui. Son parent est donc
    // déjà déclaré quand on le cherche.
    for (const pci::PciDevice& function : m_bus) {
        const auto name = NameOf(function.address);
        if (name.IsTruncated()) {
            continue;
        }

        DeviceDescription description{};
        description.name     = name.View();
        description.bus          = BusKind::Pci;
        description.parent       = m_device;
        description.bus_data     = &function;
        description.device_class = ClassifyPci(function.class_code);

        description.pci.vendor           = function.vendor;
        description.pci.device           = function.device;
        description.pci.subsystem_vendor = function.subsystem_vendor;
        description.pci.subsystem        = function.subsystem;
        description.pci.class_code       = function.class_code;
        description.pci.subclass         = function.subclass;
        description.pci.prog_interface   = function.prog_interface;
        description.pci.revision         = function.revision;

        for (std::size_t index = 0; index < bridge_count; ++index) {
            const pci::PciDevice& bridge = *bridges[index].function;
            if (bridge.address.Segment() == function.address.Segment() &&
                bridge.secondary_bus == function.address.Bus()) {
                description.parent = bridges[index].device;
                break;
            }
        }

        if (!function.IsBridge()) {
            DescribeResources(function, description);
        }

        // Un échec — table pleine — laisse la fonction sans `Device`, mais
        // le reste du bus reste utilisable ; `RejectedCount` le rapporte.
        const auto added = manager.AddDevice(description);
        if (added.IsError()) {
            continue;
        }
        ++m_declared;

        if (function.IsBridge() && bridge_count < pci::MAX_DEVICES) {
            bridges[bridge_count++] = DeclaredBridge{&function, added.Value()};
        }
    }
}

void PciHostBridge::RemoveFunctions() {
    // Un enfant en cours de sondage sur un autre cœur rendrait `Busy` : on
    // n'insiste pas, le gestionnaire le retirera avec le pont lui-même.
    (void)Devices().RemoveChildren(*m_device);
    m_declared = 0;
}

const pci::PciDevice* PciFunction(const Device& device) {
    if (device.Bus() != BusKind::Pci) {
        return nullptr;
    }
    return static_cast<const pci::PciDevice*>(device.BusData());
}

} // namespace aura::kernel::dev

namespace aura::kernel::pci {

lib::Option<PciBus*> Pci() {
    if (dev::g_host == nullptr) {
        return lib::NONE;
    }
    return lib::Some{&dev::g_host->Enumerator()};
}

} // namespace aura::kernel::pci
