#include "dev/buses/virtual_bus.hpp"

#include "dev/manager.hpp"

namespace aura::kernel::dev {

namespace {

    struct VirtualDevice {
        const char* name;
        const char* compatible;
    };

    constexpr VirtualDevice VIRTUAL_DEVICES[] = {
        {"null",    "aura,null"},
        {"zero",    "aura,zero"},
        {"full",    "aura,full"},
        {"console", "aura,console"},
        {"ram0",    "aura,ramdisk"},
        {"rtc",     "aura,rtc"},
    };

} /* namespace */

DeviceStatus VirtualBus::Scan(DriverManager& manager, Device& root) {
    DeviceStatus status{};

    for (const VirtualDevice& entry : VIRTUAL_DEVICES) {
        DeviceDescription description{};
        description.name       = lib::StringView{entry.name};
        description.bus        = BusKind::Virtual;
        description.parent     = &root;
        description.compatible = lib::StringView{entry.compatible};

        // Un échec n'arrête pas le parcours : les autres périphériques n'ont
        // aucune raison d'en pâtir. Le premier est rapporté.
        const auto added = manager.AddDevice(description);
        if (added.IsError() && status.IsOk()) {
            status = lib::Err(added.Error());
        }
    }
    return status;
}

} // namespace aura::kernel::dev
