#include "dev/virtio/virtio.hpp"

#include "dev/manager.hpp"
#include "hal/cpu.hpp"
#include "lib/text.hpp"
#include "kernel/memory.hpp"
#include "memory/sync/atomic.hpp"
#include "memory/sync/lock_guard.hpp"

namespace aura::kernel::dev::virtio {

namespace {

    /// Tours d'attente avant de conclure que le périphérique ne répondra pas.
    /// Compté en itérations et non en temps : la file sert dès l'amorçage,
    /// avant que l'horloge monotone ne soit en service.
    constexpr std::uint64_t POLL_LIMIT = 50'000'000;

    // --- Descripteur (§2.7.5) : 16 octets ---
    constexpr std::uint32_t DESCRIPTOR_SIZE = 16;
    constexpr std::uint32_t DESC_ADDRESS    = 0;
    constexpr std::uint32_t DESC_LENGTH     = 8;
    constexpr std::uint32_t DESC_FLAGS      = 12;
    constexpr std::uint32_t DESC_NEXT       = 14;

    constexpr std::uint16_t DESC_F_NEXT  = 1;
    constexpr std::uint16_t DESC_F_WRITE = 2;

    // --- Anneau du pilote (§2.7.6) : flags, idx, ring[taille], used_event ---
    constexpr std::uint32_t RING_INDEX   = 2;
    constexpr std::uint32_t RING_ENTRIES = 4;

    // --- Anneau du périphérique (§2.7.8) : flags, idx, {id, len}[taille] ---
    constexpr std::uint32_t USED_ELEMENT_SIZE = 8;

    [[nodiscard]] constexpr std::uint32_t AlignUp(std::uint32_t value, std::uint32_t alignment) {
        return (value + alignment - 1) & ~(alignment - 1);
    }

} /* namespace */

// ============================================================================
// TRANSPORT
// ============================================================================

std::uint64_t Transport::ReadConfig64(std::uint32_t offset) {
    // Deux lectures de 32 bits ne sont pas atomiques : le périphérique peut
    // changer la valeur entre les deux. La génération le dit, et l'on relit.
    for (;;) {
        const std::uint32_t before = ConfigGeneration();
        const std::uint64_t low    = ReadConfig32(offset);
        const std::uint64_t high   = ReadConfig32(offset + 4);
        if (ConfigGeneration() == before) {
            return low | (high << 32);
        }
    }
}

DeviceStatus Transport::Reset() {
    WriteStatus(0);
    // Sur PCI, la spécification exige d'attendre que l'état relu soit nul :
    // c'est la confirmation que le périphérique a lâché ses files.
    for (std::uint64_t attempt = 0; attempt < POLL_LIMIT; ++attempt) {
        if (ReadStatus() == 0) {
            return {};
        }
        HAL::CPU::Relax();
    }
    return lib::Err(DeviceError::Timeout);
}

Transport* TransportOf(const Device& device) {
    if (device.Bus() != BusKind::Virtio) {
        return nullptr;
    }
    // Le transport a déclaré ce périphérique en y rangeant son propre pointeur ;
    // `bus_data` est constant parce qu'il sert aussi aux fonctions PCI, que
    // personne ne doit modifier. Le transport, lui, se pilote.
    return static_cast<Transport*>(const_cast<void*>(device.BusData()));
}

DeviceStatus DeclareDevice(Device& parent, Transport& transport) {
    lib::BasicString<24> compatible;
    compatible.Append("virtio,device").AppendHex(transport.DeviceId());

    DeviceDescription description{};
    description.bus        = BusKind::Virtio;
    description.parent     = &parent;
    description.compatible = compatible.View();
    description.bus_data   = &transport;

    // Le premier numéro libre : deux transports peuvent déclarer au même
    // moment, et le gestionnaire seul sait quels noms sont pris.
    for (unsigned number = 0; number < 64; ++number) {
        lib::BasicString<MAX_DEVICE_NAME> name;
        name.Append("virtio").AppendDecimal(number);
        description.name = name.View();

        const auto added = Devices().AddDevice(description);
        if (added.IsOk()) {
            return {};
        }
        if (added.Error() != DeviceError::AlreadyExists) {
            return lib::Err(added.Error());
        }
    }
    return lib::Err(DeviceError::NoSpace);
}

// ============================================================================
// DMA
// ============================================================================

DeviceResult<DmaAccess> DmaAccess::Enable(Transport& transport) {
    const auto enabled = transport.EnableDma();
    if (enabled.IsError()) {
        return lib::Err(enabled.Error());
    }
    return lib::Ok(DmaAccess{transport});
}

DmaAccess& DmaAccess::operator=(DmaAccess&& other) noexcept {
    if (this != &other) {
        if (m_transport != nullptr) {
            m_transport->DisableDma();
        }
        m_transport       = other.m_transport;
        other.m_transport = nullptr;
    }
    return *this;
}

DmaAccess::~DmaAccess() {
    if (m_transport != nullptr) {
        m_transport->DisableDma();
    }
}

// ============================================================================
// ACTIVATION
// ============================================================================

DeviceResult<Activation> Activation::Begin(Transport& transport, std::uint64_t wanted) {
    const auto reset = transport.Reset();
    if (reset.IsError()) {
        return lib::Err(reset.Error());
    }

    // À partir d'ici, tout échec doit laisser le périphérique réinitialisé :
    // l'activation le fait en sortant de portée.
    Activation activation{transport};

    transport.WriteStatus(Status::ACKNOWLEDGE);
    transport.WriteStatus(Status::ACKNOWLEDGE | Status::DRIVER);

    const std::uint64_t offered  = transport.DeviceFeatures();
    const std::uint64_t accepted = offered & (wanted | Feature::VERSION_1);
    if ((accepted & Feature::VERSION_1) == 0) {
        // Interface legacy seule : sa disposition des files est autre.
        transport.WriteStatus(Status::FAILED);
        return lib::Err(DeviceError::NotSupported);
    }

    transport.WriteDriverFeatures(accepted);
    transport.WriteStatus(Status::ACKNOWLEDGE | Status::DRIVER | Status::FEATURES_OK);

    // Le périphérique peut refuser une combinaison : il retire alors le bit,
    // et c'est la seule façon qu'il a de le dire.
    if ((transport.ReadStatus() & Status::FEATURES_OK) == 0) {
        transport.WriteStatus(Status::FAILED);
        return lib::Err(DeviceError::NotSupported);
    }

    activation.m_features = accepted;
    return lib::Ok(std::move(activation));
}

DeviceStatus Activation::Complete() {
    if (m_transport == nullptr) {
        return lib::Err(DeviceError::NotPresent);
    }
    m_transport->WriteStatus(static_cast<std::uint8_t>(m_transport->ReadStatus() | Status::DRIVER_OK));
    if ((m_transport->ReadStatus() & (Status::NEEDS_RESET | Status::FAILED)) != 0) {
        return lib::Err(DeviceError::HardwareError);
    }
    return {};
}

Activation& Activation::operator=(Activation&& other) noexcept {
    if (this != &other) {
        if (m_transport != nullptr) {
            (void)m_transport->Reset();
        }
        m_transport       = other.m_transport;
        m_features        = other.m_features;
        other.m_transport = nullptr;
    }
    return *this;
}

Activation::~Activation() {
    if (m_transport != nullptr) {
        // Après confirmation, le périphérique ne lit ni n'écrit plus aucune
        // file : les tampons peuvent être rendus sans risque.
        (void)m_transport->Reset();
    }
}

// ============================================================================
// FILE VIRTUELLE
// ============================================================================

DeviceResult<lib::Box<Virtqueue>> Virtqueue::Create(Transport& transport, std::uint16_t index) {
    const std::uint16_t maximum = transport.QueueMaxSize(index);
    if (maximum == 0) {
        return lib::Err(DeviceError::NotPresent);
    }
    if (!memory::Dma().IsReady()) {
        return lib::Err(DeviceError::ProbeDeferred);
    }

    auto queue = lib::Box<Virtqueue>::TryMake(transport, index);
    if (queue.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }
    Virtqueue& self = *queue.Value();

    self.m_size          = (maximum < PREFERRED_SIZE) ? maximum : PREFERRED_SIZE;
    self.m_driver_offset = DESCRIPTOR_SIZE * self.m_size;
    // Alignements exigés : 16 pour la table, 2 pour l'anneau du pilote, 4 pour
    // celui du périphérique. Le second suit la table, qui est déjà alignée.
    self.m_device_offset =
        AlignUp(self.m_driver_offset + RING_ENTRIES + 2u * self.m_size + 2u, 4);
    const std::uint32_t bytes = self.m_device_offset + RING_ENTRIES + USED_ELEMENT_SIZE * self.m_size;

    memory::DmaConstraints constraints{};
    constraints.direction = memory::DmaDirection::Bidirectional;
    auto ring = memory::Dma().Allocate(AlignUp(bytes, static_cast<std::uint32_t>(memory::Page::SIZE)),
                                       constraints);
    if (ring.IsError()) {
        return lib::Err(DeviceError::NoMemory);
    }
    self.m_ring = std::move(ring.Value());
    memset(self.m_ring.Data(), 0, self.m_ring.Bytes());
    self.m_ring.PrepareForDevice();

    const memory::DeviceAddress base = self.m_ring.Device();
    const auto enabled = transport.EnableQueue(index, self.m_size, base,
                                               base + self.m_driver_offset,
                                               base + self.m_device_offset);
    if (enabled.IsError()) {
        return lib::Err(enabled.Error());
    }
    return lib::Ok(std::move(queue.Value()));
}

DeviceResult<std::uint32_t> Virtqueue::Submit(lib::Span<const Segment> chain) {
    const memory::LockGuard guard(m_lock);

    if (m_broken) {
        return lib::Err(DeviceError::HardwareError);
    }
    if (chain.IsEmpty() || chain.Size() > MAX_CHAIN || chain.Size() > m_size) {
        return lib::Err(DeviceError::InvalidArgument);
    }

    // Une seule chaîne en vol à la fois, verrou tenu : les premiers
    // descripteurs sont donc toujours libres, et aucune liste libre n'est à
    // tenir.
    for (std::size_t index = 0; index < chain.Size(); ++index) {
        const std::uint32_t slot  = static_cast<std::uint32_t>(index) * DESCRIPTOR_SIZE;
        const bool          last  = index + 1 == chain.Size();
        std::uint16_t       flags = last ? 0 : DESC_F_NEXT;
        if (chain[index].device_writes) {
            flags = static_cast<std::uint16_t>(flags | DESC_F_WRITE);
        }
        At<std::uint64_t>(slot + DESC_ADDRESS) = chain[index].address.Value();
        At<std::uint32_t>(slot + DESC_LENGTH)  = chain[index].length;
        At<std::uint16_t>(slot + DESC_FLAGS)   = flags;
        At<std::uint16_t>(slot + DESC_NEXT)    = static_cast<std::uint16_t>(last ? 0 : index + 1);
    }

    // La tête de chaîne dans l'anneau, puis l'indice : dans cet ordre, et
    // séparés par une barrière — le périphérique qui verrait l'indice avant
    // l'entrée lirait une tête périmée.
    const std::uint16_t published = At<std::uint16_t>(m_driver_offset + RING_INDEX);
    At<std::uint16_t>(m_driver_offset + RING_ENTRIES + 2u * (published % m_size)) = 0;
    memory::Fence();
    At<std::uint16_t>(m_driver_offset + RING_INDEX) = static_cast<std::uint16_t>(published + 1);

    m_ring.PrepareForDevice();
    memory::Fence();
    m_transport->Notify(m_index);

    for (std::uint64_t attempt = 0; attempt < POLL_LIMIT; ++attempt) {
        m_ring.CompleteFromDevice();
        if (At<std::uint16_t>(m_device_offset + RING_INDEX) != m_last_used) {
            // L'indice avant l'élément : même raison, dans l'autre sens.
            memory::Fence();
            const std::uint32_t element =
                m_device_offset + RING_ENTRIES + USED_ELEMENT_SIZE * (m_last_used % m_size);
            const std::uint32_t written = At<std::uint32_t>(element + 4);
            ++m_last_used;
            return lib::Ok(written);
        }
        HAL::CPU::Relax();
    }

    m_broken = true;
    return lib::Err(DeviceError::Timeout);
}

DeviceStatus Virtqueue::Arm(std::uint16_t slot, const Segment& buffer) {
    const memory::LockGuard guard(m_lock);
    if (slot >= m_size) {
        return lib::Err(DeviceError::InvalidArgument);
    }
    const std::uint32_t entry = static_cast<std::uint32_t>(slot) * DESCRIPTOR_SIZE;
    At<std::uint64_t>(entry + DESC_ADDRESS) = buffer.address.Value();
    At<std::uint32_t>(entry + DESC_LENGTH)  = buffer.length;
    At<std::uint16_t>(entry + DESC_FLAGS)   = buffer.device_writes ? DESC_F_WRITE : 0;
    At<std::uint16_t>(entry + DESC_NEXT)    = 0;
    memory::Fence();
    const std::uint16_t published = At<std::uint16_t>(m_driver_offset + RING_INDEX);
    At<std::uint16_t>(m_driver_offset + RING_ENTRIES + 2u * (published % m_size)) = slot;
    memory::Fence();
    At<std::uint16_t>(m_driver_offset + RING_INDEX) = static_cast<std::uint16_t>(published + 1);
    m_ring.PrepareForDevice();
    return {};
}

bool Virtqueue::Reap(std::uint16_t& slot, std::uint32_t& written) {
    const memory::LockGuard guard(m_lock);
    m_ring.CompleteFromDevice();
    if (At<std::uint16_t>(m_device_offset + RING_INDEX) == m_last_used) {
        return false;
    }
    memory::Fence();
    const std::uint32_t element =
        m_device_offset + RING_ENTRIES + USED_ELEMENT_SIZE * (m_last_used % m_size);
    slot    = static_cast<std::uint16_t>(At<std::uint32_t>(element));
    written = At<std::uint32_t>(element + 4);
    ++m_last_used;
    return true;
}

void Virtqueue::Rearm(std::uint16_t slot) {
    const memory::LockGuard guard(m_lock);
    const std::uint16_t published = At<std::uint16_t>(m_driver_offset + RING_INDEX);
    At<std::uint16_t>(m_driver_offset + RING_ENTRIES + 2u * (published % m_size)) = slot;
    memory::Fence();
    At<std::uint16_t>(m_driver_offset + RING_INDEX) = static_cast<std::uint16_t>(published + 1);
    m_ring.PrepareForDevice();
}

void Virtqueue::Kick() {
    memory::Fence();
    m_transport->Notify(m_index);
}

} // namespace aura::kernel::dev::virtio
