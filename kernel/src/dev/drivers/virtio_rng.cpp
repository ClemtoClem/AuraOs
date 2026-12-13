#include "dev/drivers/virtio_rng.hpp"

#include "kernel/memory.hpp"
#include "memory/sync/lock_guard.hpp"

namespace aura::kernel::dev {

namespace {

    /// Requêtes rendues vides tolérées d'affilée avant de conclure à une panne.
    constexpr unsigned MAX_EMPTY = 8;

} /* namespace */

DeviceResult<lib::Box<VirtioRng>> VirtioRng::Create(Device& device) {
    virtio::Transport* transport = virtio::TransportOf(device);
    if (transport == nullptr) {
        return lib::Err(DeviceError::NotSupported);
    }
    if (!memory::Dma().IsReady()) {
        return lib::Err(DeviceError::ProbeDeferred);
    }

    auto rng = lib::Box<VirtioRng>::TryMake(*transport);
    if (rng.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }
    VirtioRng& self = *rng.Value();

    auto dma = virtio::DmaAccess::Enable(*transport);
    if (dma.IsError()) {
        return lib::Err(dma.Error());
    }
    self.m_dma = std::move(dma.Value());

    // Aucune fonctionnalité propre : seule VERSION_1 est négociée.
    auto activation = virtio::Activation::Begin(*transport, 0);
    if (activation.IsError()) {
        return lib::Err(activation.Error());
    }
    self.m_activation = std::move(activation.Value());

    auto queue = virtio::Virtqueue::Create(*transport, 0);
    if (queue.IsError()) {
        return lib::Err(queue.Error());
    }
    self.m_queue = std::move(queue.Value());

    memory::DmaConstraints constraints{};
    constraints.direction = memory::DmaDirection::FromDevice;
    auto buffer = memory::Dma().Allocate(memory::Page::SIZE, constraints);
    if (buffer.IsError()) {
        return lib::Err(DeviceError::NoMemory);
    }
    self.m_buffer = std::move(buffer.Value());

    const auto started = self.m_activation.Complete();
    if (started.IsError()) {
        return lib::Err(started.Error());
    }

    auto node = fs::DeviceFileSystem().Publish("hwrng", self);
    if (node.IsError()) {
        return lib::Err(fs::ToDeviceError(node.Error()));
    }
    self.m_node = std::move(node.Value());
    return lib::Ok(std::move(rng.Value()));
}

DeviceResult<std::size_t> VirtioRng::Read(lib::Span<std::uint8_t> destination) {
    const memory::LockGuard guard(m_lock);

    std::size_t done  = 0;
    unsigned    empty = 0;
    while (done < destination.Size()) {
        const std::size_t   left  = destination.Size() - done;
        const std::uint32_t asked = static_cast<std::uint32_t>(left < VIRTIO_RNG_CHUNK ? left : VIRTIO_RNG_CHUNK);

        const virtio::Segment segment{m_buffer.Device(), asked, true};
        const auto            written = m_queue->Submit(lib::Span<const virtio::Segment>{&segment, 1});
        if (written.IsError()) {
            // Ce qui a déjà été lu reste valable : on le rend plutôt que
            // de le jeter avec l'erreur.
            if (done != 0) {
                break;
            }
            return lib::Err(written.Error());
        }

        // Le périphérique peut rendre moins que demandé, voire rien quand
        // l'hôte est à court. Un « rien » isolé n'est pas une fin de flux —
        // l'entropie n'en a pas — mais une série l'est pour la machine.
        const std::uint32_t got = (written.Value() < asked) ? written.Value() : asked;
        if (got == 0) {
            if (++empty >= MAX_EMPTY) {
                break;
            }
            continue;
        }
        empty = 0;

        m_buffer.CompleteFromDevice();
        memcpy(destination.Data() + done, m_buffer.Data(), got);
        done += got;
    }

    if (done == 0 && !destination.IsEmpty()) {
        return lib::Err(DeviceError::Timeout);
    }
    return lib::Ok(done);
}

DeviceResult<std::size_t> VirtioRng::Write(lib::Span<const std::uint8_t> /*source*/) {
    return lib::Err(DeviceError::NotSupported);
}

} // namespace aura::kernel::dev
