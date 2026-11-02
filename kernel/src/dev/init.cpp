#include "dev/init.hpp"

#include "dev/buses/pci_bus.hpp"
#include "dev/buses/platform_bus.hpp"
#include "dev/buses/virtual_bus.hpp"
#include "dev/drivers/console.hpp"
#include "dev/drivers/mem.hpp"
#include "dev/drivers/pci_host.hpp"
#include "dev/drivers/ram_disk.hpp"
#include "dev/drivers/rtc.hpp"
#include "dev/drivers/virtio_blk.hpp"
#include "dev/drivers/virtio_rng.hpp"
#include "dev/virtio/mmio_transport.hpp"
#include "dev/virtio/pci_transport.hpp"
#include "dev/manager.hpp"
#include "fs/devfs.hpp"

namespace kernel::dev {

namespace {

    /**
     * @brief Les pilotes et les bus intégrés au noyau.
     *
     * Regroupés en un seul objet, bâti explicitement : ce sont des objets
     * polymorphes, et un global à destructeur virtuel réclamerait
     * `__cxa_atexit`, que le noyau ne fournit pas.
     */
    struct BuiltIn {
        MemDriver     mem;
        ConsoleDriver console;
        RamDiskDriver ram_disk;
        PciHostDriver pci_host;
        RtcDriver     rtc;

        virtio::MmioTransportDriver virtio_mmio;
        virtio::PciTransportDriver  virtio_pci;
        VirtioBlkDriver             virtio_blk;
        VirtioRngDriver             virtio_rng;

        VirtualBus  virtual_bus;
        PlatformBus platform_bus;
        PciBus      pci_bus;
    };

    alignas(BuiltIn) std::uint8_t g_builtin_storage[sizeof(BuiltIn)];
    BuiltIn*                      g_builtin = nullptr;

    /// Garde la première erreur, ignore l'absence d'un bus.
    void Keep(DeviceStatus& first, const DeviceStatus& outcome) {
        if (outcome.IsError() && outcome.Error() != DeviceError::NotPresent && first.IsOk()) {
            first = outcome;
        }
    }

} /* namespace */

DeviceStatus InitialiseDevices() {
    if (g_builtin != nullptr) {
        return lib::Err(DeviceError::AlreadyExists);
    }

    const auto devfs = fs::InitialiseDeviceFileSystem();
    if (devfs.IsError()) {
        // Sans `/dev`, aucun pilote ne pourrait publier : inutile d'aller plus loin.
        return lib::Err(fs::ToDeviceError(devfs.Error()));
    }

    g_builtin = new (static_cast<void*>(g_builtin_storage)) BuiltIn();

    DriverManager& manager = Devices();
    DeviceStatus   first{};

    Keep(first, manager.RegisterDriver(g_builtin->mem));
    Keep(first, manager.RegisterDriver(g_builtin->console));
    Keep(first, manager.RegisterDriver(g_builtin->ram_disk));
    Keep(first, manager.RegisterDriver(g_builtin->pci_host));
    Keep(first, manager.RegisterDriver(g_builtin->rtc));
    Keep(first, manager.RegisterDriver(g_builtin->virtio_mmio));
    Keep(first, manager.RegisterDriver(g_builtin->virtio_pci));
    Keep(first, manager.RegisterDriver(g_builtin->virtio_blk));
    Keep(first, manager.RegisterDriver(g_builtin->virtio_rng));

    Keep(first, manager.RegisterBus(g_builtin->virtual_bus));
    Keep(first, manager.RegisterBus(g_builtin->platform_bus));
    Keep(first, manager.RegisterBus(g_builtin->pci_bus));

    return first;
}

DeviceSummary Summarise() {
    DriverManager& manager = Devices();

    DeviceSummary summary{};
    summary.buses    = manager.BusCount();
    summary.drivers  = manager.DriverCount();
    summary.devices  = manager.DeviceCount();
    summary.bound    = manager.BoundCount();
    summary.deferred = manager.DeferredCount();
    summary.rejected = manager.RejectedCount();
    if (g_builtin != nullptr) {
        summary.platform_skipped = g_builtin->platform_bus.SkippedCount();
    }
    return summary;
}

} // namespace kernel::dev
