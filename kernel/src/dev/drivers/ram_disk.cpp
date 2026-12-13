#include "dev/drivers/ram_disk.hpp"

#include "kernel/memory.hpp"
#include "lib/text.hpp"
#include "memory/vmm/page_table.hpp"

namespace aura::kernel::dev {

namespace {

    namespace Page = memory::Page;

    /// Noms conviviaux essayés : `disk0` à `disk15`.
    constexpr unsigned MAX_DISK_ALIASES = 16;

} /* namespace */

// ============================================================================
// SUPPORT
// ============================================================================

DeviceResult<lib::Box<RamDiskStorage>> RamDiskStorage::Create(
    memory::PhysicalMemoryManager& frames, std::size_t pages) {
    if (pages == 0 || pages > RAMDISK_MAX_PAGES) {
        return lib::Err(DeviceError::InvalidArgument);
    }

    auto storage = lib::Box<RamDiskStorage>::TryMake(frames);
    if (storage.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }

    RamDiskStorage& disk = *storage.Value();
    while (disk.m_count < pages) {
        const auto page = frames.AllocatePage();
        if (page.IsError()) {
            // Le `Box` détruit le support en sortant : les trames déjà prises
            // sont rendues par le destructeur, sans rien écrire de plus ici.
            return lib::Err(DeviceError::NoMemory);
        }

        // Un disque neuf doit être vide : sans cela, il exposerait ce que le
        // précédent propriétaire de la trame y avait laissé.
        memset(memory::DirectPointer<void>(page.Value().Address()), 0, Page::SIZE);
        disk.m_pages[disk.m_count++] = page.Value();
    }
    return lib::Ok(std::move(storage.Value()));
}

RamDiskStorage::~RamDiskStorage() {
    for (std::size_t index = 0; index < m_count; ++index) {
        m_frames->ReleaseReference(m_pages[index]);
    }
    m_count = 0;
}

std::uint64_t RamDiskStorage::BlockCount() const {
    return static_cast<std::uint64_t>(m_count) * Page::SIZE / RAMDISK_BLOCK_SIZE;
}

std::uint8_t* RamDiskStorage::Locate(std::uint64_t offset, std::size_t& room) const {
    const auto page   = static_cast<std::size_t>(offset / Page::SIZE);
    const auto inside = static_cast<std::size_t>(offset % Page::SIZE);
    room              = static_cast<std::size_t>(Page::SIZE) - inside;
    return memory::DirectPointer<std::uint8_t>(m_pages[page].Address()) + inside;
}

DeviceStatus RamDiskStorage::DoRead(std::uint64_t first, std::uint64_t /*count*/,
                                    lib::Span<std::uint8_t> destination) {
    const std::uint64_t offset = first * RAMDISK_BLOCK_SIZE;

    std::size_t done = 0;
    while (done < destination.Size()) {
        std::size_t         room  = 0;
        const std::uint8_t* frame = Locate(offset + done, room);
        const std::size_t   chunk = (room < destination.Size() - done) ? room : destination.Size() - done;
        memcpy(destination.Data() + done, frame, chunk);
        done += chunk;
    }
    return {};
}

DeviceStatus RamDiskStorage::DoWrite(std::uint64_t first, std::uint64_t /*count*/,
                                     lib::Span<const std::uint8_t> source) {
    const std::uint64_t offset = first * RAMDISK_BLOCK_SIZE;

    std::size_t done = 0;
    while (done < source.Size()) {
        std::size_t       room  = 0;
        std::uint8_t*     frame = Locate(offset + done, room);
        const std::size_t chunk = (room < source.Size() - done) ? room : source.Size() - done;
        memcpy(frame, source.Data() + done, chunk);
        done += chunk;
    }
    return {};
}

// ============================================================================
// INSTANCE
// ============================================================================

DeviceResult<lib::Box<RamDisk>> RamDisk::Create(Device& device) {
    auto disk = lib::Box<RamDisk>::TryMake();
    if (disk.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }
    RamDisk& instance = *disk.Value();

    auto storage = RamDiskStorage::Create(memory::PhysicalMemory(), RAMDISK_DEFAULT_PAGES);
    if (storage.IsError()) {
        return lib::Err(storage.Error());
    }
    instance.m_storage = std::move(storage.Value());

    fs::DevFs& devfs = fs::DeviceFileSystem();
    auto       node  = devfs.Publish(device.Name(), *instance.m_storage);
    if (node.IsError()) {
        return lib::Err(fs::ToDeviceError(node.Error()));
    }
    instance.m_node = std::move(node.Value());

    // Le nom convivial est le premier `diskN` libre. Son absence n'est pas un
    // échec : le nœud brut suffit à servir le disque.
    for (unsigned number = 0; number < MAX_DISK_ALIASES; ++number) {
        lib::BasicString<15> alias;
        alias.Append("disk").AppendDecimal(number);

        auto link = devfs.Alias(alias.View(), device.Name());
        if (link.IsOk()) {
            instance.m_alias = std::move(link.Value());
            break;
        }
    }

    return lib::Ok(std::move(disk.Value()));
}

} // namespace aura::kernel::dev
