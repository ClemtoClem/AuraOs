#include "dev/drivers/virtio_blk.hpp"

#include "kernel/memory.hpp"
#include "lib/text.hpp"
#include "memory/sync/lock_guard.hpp"

namespace aura::kernel::dev {

namespace {

    // Fonctionnalités propres au disque (§5.2.3).
    constexpr std::uint64_t F_RO    = 1ull << 5;
    constexpr std::uint64_t F_FLUSH = 1ull << 9;

    // Configuration (§5.2.4) : la capacité, en secteurs de 512 octets.
    constexpr std::uint32_t CONFIG_CAPACITY = 0;

    // Types de requête et états (§5.2.6).
    constexpr std::uint32_t T_IN    = 0;
    constexpr std::uint32_t T_OUT   = 1;
    constexpr std::uint32_t T_FLUSH = 4;

    constexpr std::uint8_t S_OK     = 0;
    constexpr std::uint8_t S_UNSUPP = 2;

    /// En-tête lu par le périphérique : type, réservé, secteur.
    constexpr std::uint32_t HEADER_BYTES  = 16;
    /// L'octet d'état suit l'en-tête dans le même tampon.
    constexpr std::uint32_t STATUS_OFFSET = HEADER_BYTES;

    constexpr unsigned MAX_NAMES = 26;

} /* namespace */

DeviceResult<lib::Box<VirtioBlk>> VirtioBlk::Create(Device& device) {
    virtio::Transport* transport = virtio::TransportOf(device);
    if (transport == nullptr) {
        return lib::Err(DeviceError::NotSupported);
    }
    if (!memory::Dma().IsReady()) {
        return lib::Err(DeviceError::ProbeDeferred);
    }

    auto disk = lib::Box<VirtioBlk>::TryMake(*transport);
    if (disk.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }
    VirtioBlk& self = *disk.Value();

    auto dma = virtio::DmaAccess::Enable(*transport);
    if (dma.IsError()) {
        return lib::Err(dma.Error());
    }
    self.m_dma = std::move(dma.Value());

    auto activation = virtio::Activation::Begin(*transport, F_RO | F_FLUSH);
    if (activation.IsError()) {
        return lib::Err(activation.Error());
    }
    self.m_activation = std::move(activation.Value());
    self.m_read_only  = self.m_activation.Has(F_RO);
    self.m_can_flush  = self.m_activation.Has(F_FLUSH);

    auto queue = virtio::Virtqueue::Create(*transport, 0);
    if (queue.IsError()) {
        return lib::Err(queue.Error());
    }
    self.m_queue = std::move(queue.Value());

    auto request = memory::Dma().Allocate(memory::Page::SIZE);
    auto bounce  = memory::Dma().Allocate(VIRTIO_BLK_BOUNCE);
    if (request.IsError() || bounce.IsError()) {
        return lib::Err(DeviceError::NoMemory);
    }
    self.m_request = std::move(request.Value());
    self.m_bounce  = std::move(bounce.Value());

    self.m_capacity = transport->ReadConfig64(CONFIG_CAPACITY);

    const auto started = self.m_activation.Complete();
    if (started.IsError()) {
        return lib::Err(started.Error());
    }

    const auto published = self.Publish();
    if (published.IsError()) {
        return lib::Err(published.Error());
    }
    return lib::Ok(std::move(disk.Value()));
}

DeviceStatus VirtioBlk::Publish() {
    fs::DevFs& devfs = fs::DeviceFileSystem();

    // `vda`, `vdb`… : le nom que Linux leur donne, au premier libre.
    for (unsigned letter = 0; letter < MAX_NAMES && !m_node.IsActive(); ++letter) {
        lib::BasicString<8> name;
        name.Append("vd").Append(static_cast<char>('a' + letter));
        auto node = devfs.Publish(name.View(), *this);
        if (node.IsOk()) {
            m_node = std::move(node.Value());
        } else if (node.Error() != fs::FsError::AlreadyExists) {
            return lib::Err(fs::ToDeviceError(node.Error()));
        }
    }
    if (!m_node.IsActive()) {
        return lib::Err(DeviceError::NoSpace);
    }

    // Le nom convivial n'est pas indispensable : son absence n'est pas un échec.
    for (unsigned number = 0; number < 16; ++number) {
        lib::BasicString<15> alias;
        alias.Append("disk").AppendDecimal(number);
        auto link = devfs.Alias(alias.View(), m_node.Name());
        if (link.IsOk()) {
            m_alias = std::move(link.Value());
            break;
        }
    }
    return {};
}

DeviceStatus VirtioBlk::Request(std::uint32_t type, std::uint64_t sector, std::uint32_t bytes) {
    auto* header = static_cast<std::uint8_t*>(m_request.Data());
    const std::uint32_t reserved = 0;
    memcpy(header + 0, &type, sizeof(type));
    memcpy(header + 4, &reserved, sizeof(reserved));
    memcpy(header + 8, &sector, sizeof(sector));
    // Une valeur que le périphérique n'écrit jamais : s'il ne répond pas,
    // l'état ne passe pas pour un succès.
    header[STATUS_OFFSET] = 0xFF;
    m_request.PrepareForDevice();

    const memory::DeviceAddress base = m_request.Device();
    virtio::Segment chain[3]{};
    std::size_t     length = 0;

    chain[length++] = virtio::Segment{base, HEADER_BYTES, false};
    if (bytes != 0) {
        chain[length++] = virtio::Segment{m_bounce.Device(), bytes, type == T_IN};
    }
    chain[length++] = virtio::Segment{base + STATUS_OFFSET, 1, true};

    const auto submitted = m_queue->Submit(lib::Span<const virtio::Segment>{chain, length});
    if (submitted.IsError()) {
        return lib::Err(submitted.Error());
    }

    m_request.CompleteFromDevice();
    const std::uint8_t status = header[STATUS_OFFSET];
    if (status == S_OK) {
        return {};
    }
    return lib::Err(status == S_UNSUPP ? DeviceError::NotSupported : DeviceError::HardwareError);
}

DeviceStatus VirtioBlk::DoRead(std::uint64_t first, std::uint64_t /*count*/,
                               lib::Span<std::uint8_t> destination) {
    const memory::LockGuard guard(m_lock);

    std::size_t done = 0;
    while (done < destination.Size()) {
        const std::size_t   left  = destination.Size() - done;
        const std::uint32_t chunk = static_cast<std::uint32_t>(left < VIRTIO_BLK_BOUNCE ? left : VIRTIO_BLK_BOUNCE);

        const auto status = Request(T_IN, first + done / VIRTIO_SECTOR_SIZE, chunk);
        if (status.IsError()) {
            return status;
        }
        m_bounce.CompleteFromDevice();
        memcpy(destination.Data() + done, m_bounce.Data(), chunk);
        done += chunk;
    }
    return {};
}

DeviceStatus VirtioBlk::DoWrite(std::uint64_t first, std::uint64_t /*count*/,
                                lib::Span<const std::uint8_t> source) {
    const memory::LockGuard guard(m_lock);

    std::size_t done = 0;
    while (done < source.Size()) {
        const std::size_t   left  = source.Size() - done;
        const std::uint32_t chunk = static_cast<std::uint32_t>(left < VIRTIO_BLK_BOUNCE ? left : VIRTIO_BLK_BOUNCE);

        memcpy(m_bounce.Data(), source.Data() + done, chunk);
        m_bounce.PrepareForDevice();
        const auto status = Request(T_OUT, first + done / VIRTIO_SECTOR_SIZE, chunk);
        if (status.IsError()) {
            return status;
        }
        done += chunk;
    }
    return {};
}

DeviceStatus VirtioBlk::Flush() {
    if (!m_can_flush) {
        // Sans cette fonctionnalité, le périphérique écrit directement : il
        // n'y a pas de cache à vider.
        return {};
    }
    const memory::LockGuard guard(m_lock);
    return Request(T_FLUSH, 0, 0);
}

} // namespace aura::kernel::dev
