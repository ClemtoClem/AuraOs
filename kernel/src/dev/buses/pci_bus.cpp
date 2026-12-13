#include "dev/buses/pci_bus.hpp"

#include "dev/manager.hpp"
#include "hal/pci.hpp"

namespace aura::kernel::dev {

DeviceStatus PciBus::Scan(DriverManager& manager, Device& root) {
    const std::size_t bridges = HAL::Pci::HostBridgeCount();
    if (bridges == 0 && !HAL::Pci::HasPortAccess()) {
        return lib::Err(DeviceError::NotPresent);
    }

    DeviceDescription description{};
    description.name       = lib::StringView{"pci-host"};
    description.bus        = BusKind::Platform;
    description.parent     = &root;
    description.compatible = lib::StringView{"aura,pci-host"};

    // Les fenêtres ECAM, à titre descriptif : le pilote les relit au registre
    // de la HAL, qui porte aussi le segment et la plage de bus de chacune.
    for (std::size_t index = 0; index < bridges; ++index) {
        const HAL::Pci::HostBridge bridge = HAL::Pci::HostBridgeAt(index);
        if (bridge.ecam_base != 0 && bridge.ecam_size != 0) {
            (void)description.AddResource(
                Resource{ResourceKind::Memory, bridge.ecam_base, bridge.ecam_size});
        }
    }

    const auto added = manager.AddDevice(description);
    if (added.IsError()) {
        return lib::Err(added.Error());
    }
    return {};
}

} // namespace aura::kernel::dev
