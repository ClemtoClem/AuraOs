#include "dev/drivers/virtio_sound.hpp"

#include <utility>

#include "audio/backend.hpp"
#include "kernel/console.hpp"
#include "kernel/memory.hpp"

namespace aura::kernel::dev {

namespace {

    constexpr std::uint32_t R_PCM_INFO       = 0x0100;
    constexpr std::uint32_t R_PCM_SET_PARAMS = 0x0101;
    constexpr std::uint32_t R_PCM_PREPARE    = 0x0102;
    constexpr std::uint32_t R_PCM_RELEASE    = 0x0103;
    constexpr std::uint32_t R_PCM_START      = 0x0104;
    constexpr std::uint32_t R_PCM_STOP       = 0x0105;
    constexpr std::uint32_t S_OK             = 0x8000;

    constexpr std::uint32_t DIRECTION_OUTPUT = 0;
    constexpr std::uint32_t FORMAT_S16       = 5;
    constexpr std::uint32_t RATE_48000       = 7;

    constexpr std::uint32_t CONTROL_REQUEST  = 0;
    constexpr std::uint32_t CONTROL_RESPONSE = 512;
    constexpr std::uint32_t CONTROL_BYTES    = 2048;

    struct Header {
        std::uint32_t code;
    };
    static_assert(sizeof(Header) == 4);

    struct QueryInfo {
        Header        hdr;
        std::uint32_t start_id;
        std::uint32_t count;
        std::uint32_t size;
    };
    static_assert(sizeof(QueryInfo) == 16);

    struct PcmInfo {
        std::uint32_t hda_fn_nid;
        std::uint32_t features;
        std::uint64_t formats;
        std::uint64_t rates;
        std::uint8_t  direction;
        std::uint8_t  channels_min;
        std::uint8_t  channels_max;
        std::uint8_t  padding[5]{};
    };
    static_assert(sizeof(PcmInfo) == 32);

    struct PcmHdr {
        Header        hdr;
        std::uint32_t stream_id;
    };
    static_assert(sizeof(PcmHdr) == 8);

    struct PcmSetParams {
        PcmHdr        hdr;
        std::uint32_t buffer_bytes;
        std::uint32_t period_bytes;
        std::uint32_t features;
        std::uint8_t  channels;
        std::uint8_t  format;
        std::uint8_t  rate;
        std::uint8_t  padding = 0;
    };
    static_assert(sizeof(PcmSetParams) == 24);

    struct PcmXfer {
        std::uint32_t stream_id;
    };
    static_assert(sizeof(PcmXfer) == 4);

    struct PcmStatus {
        std::uint32_t status;
        std::uint32_t latency_bytes;
    };
    static_assert(sizeof(PcmStatus) == 8);

    bool PlayThunk(void* context, const std::int16_t* pcm, std::uint32_t frames) {
        return static_cast<VirtioSound*>(context)->Play(pcm, frames);
    }
    void StopThunk(void* context) {
        static_cast<VirtioSound*>(context)->Stop();
    }
    bool VolumeThunk(void* context, std::uint32_t percent) {
        return static_cast<VirtioSound*>(context)->SetVolume(percent);
    }

    constexpr audio::detail::BackendOps OPS{PlayThunk, StopThunk, VolumeThunk};

} /* namespace */

bool VirtioSound::SendControl(const void* request, std::uint32_t request_bytes,
                              std::uint32_t response_bytes) {
    if (request_bytes == 0 || request_bytes > CONTROL_RESPONSE ||
        response_bytes == 0 ||
        response_bytes > CONTROL_BYTES - CONTROL_RESPONSE) {
        return false;
    }
    auto* base = static_cast<std::uint8_t*>(m_control.Data());
    memcpy(base + CONTROL_REQUEST, request, request_bytes);
    memset(base + CONTROL_RESPONSE, 0, response_bytes);
    m_control.PrepareForDevice();

    const virtio::Segment chain[2] = {
        virtio::Segment{m_control.Device() + CONTROL_REQUEST, request_bytes, false},
        virtio::Segment{m_control.Device() + CONTROL_RESPONSE, response_bytes, true},
    };
    const auto written = m_control_queue->Submit(
        lib::Span<const virtio::Segment>{chain, 2});
    if (written.IsError()) {
        return false;
    }
    m_control.CompleteFromDevice();
    Header response{};
    memcpy(&response, base + CONTROL_RESPONSE, sizeof(response));
    return response.code == S_OK;
}

bool VirtioSound::ConfigureStream() {
    const std::uint32_t count = m_streams < 8 ? m_streams : 8;
    if (count == 0) return false;

    QueryInfo query{};
    query.hdr.code = R_PCM_INFO;
    query.start_id = 0;
    query.count = count;
    query.size = sizeof(PcmInfo);
    const std::uint32_t response_bytes = static_cast<std::uint32_t>(
        sizeof(Header) + count * sizeof(PcmInfo));
    if (!SendControl(&query, sizeof(query), response_bytes)) {
        return false;
    }
    bool found = false;
    for (std::uint32_t index = 0; index < count; ++index) {
        PcmInfo info{};
        memcpy(&info,
               static_cast<const std::uint8_t*>(m_control.Data()) +
                   CONTROL_RESPONSE + sizeof(Header) + index * sizeof(PcmInfo),
               sizeof(info));
        const bool supports_format = (info.formats & (1ull << FORMAT_S16)) != 0;
        const bool supports_rate = (info.rates & (1ull << RATE_48000)) != 0;
        if (info.direction == DIRECTION_OUTPUT && supports_format &&
            supports_rate && info.channels_min <= 2 && info.channels_max >= 2) {
            m_stream = index;
            found = true;
            break;
        }
    }
    if (!found) return false;

    PcmSetParams params{};
    params.hdr.hdr.code = R_PCM_SET_PARAMS;
    params.hdr.stream_id = m_stream;
    params.buffer_bytes = PCM_BYTES;
    params.period_bytes = PERIOD_BYTES;
    params.features = 0;
    params.channels = 2;
    params.format = static_cast<std::uint8_t>(FORMAT_S16);
    params.rate = static_cast<std::uint8_t>(RATE_48000);
    if (!SendControl(&params, sizeof(params), sizeof(Header))) {
        return false;
    }

    PcmHdr prepare{};
    prepare.hdr.code = R_PCM_PREPARE;
    prepare.stream_id = m_stream;
    if (!SendControl(&prepare, sizeof(prepare), sizeof(Header))) {
        return false;
    }
    PcmHdr start{};
    start.hdr.code = R_PCM_START;
    start.stream_id = m_stream;
    if (!SendControl(&start, sizeof(start), sizeof(Header))) {
        return false;
    }
    m_started = true;
    return true;
}

DeviceResult<lib::Box<VirtioSound>> VirtioSound::Create(Device& device) {
    virtio::Transport* transport = virtio::TransportOf(device);
    if (transport == nullptr) {
        return lib::Err(DeviceError::NotSupported);
    }
    if (!memory::Dma().IsReady()) {
        return lib::Err(DeviceError::ProbeDeferred);
    }
    auto instance = lib::Box<VirtioSound>::TryMake(*transport);
    if (instance.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }
    VirtioSound& self = *instance.Value();

    auto dma = virtio::DmaAccess::Enable(*transport);
    if (dma.IsError()) {
        return lib::Err(dma.Error());
    }
    self.m_dma = std::move(dma.Value());

    auto activation = virtio::Activation::Begin(*transport, 0);
    if (activation.IsError()) {
        return lib::Err(activation.Error());
    }
    self.m_activation = std::move(activation.Value());

    self.m_streams = transport->ReadConfig32(4);
    if (self.m_streams == 0) {
        return lib::Err(DeviceError::NotSupported);
    }

    auto control_queue = virtio::Virtqueue::Create(*transport, 0);
    if (control_queue.IsError()) {
        return lib::Err(control_queue.Error());
    }
    self.m_control_queue = std::move(control_queue.Value());

    auto tx_queue = virtio::Virtqueue::Create(*transport, 2);
    if (tx_queue.IsError()) {
        return lib::Err(tx_queue.Error());
    }
    self.m_tx_queue = std::move(tx_queue.Value());

    memory::DmaConstraints control_constraints{};
    control_constraints.direction = memory::DmaDirection::Bidirectional;
    auto control = memory::Dma().Allocate(CONTROL_BYTES, control_constraints);
    if (control.IsError()) {
        return lib::Err(DeviceError::NoMemory);
    }
    self.m_control = std::move(control.Value());

    memory::DmaConstraints pcm_constraints{};
    pcm_constraints.direction = memory::DmaDirection::ToDevice;
    auto pcm = memory::Dma().Allocate(PCM_BYTES + sizeof(PcmXfer), pcm_constraints);
    if (pcm.IsError()) {
        return lib::Err(DeviceError::NoMemory);
    }
    self.m_pcm = std::move(pcm.Value());

    memory::DmaConstraints status_constraints{};
    status_constraints.direction = memory::DmaDirection::FromDevice;
    auto status = memory::Dma().Allocate(sizeof(PcmStatus), status_constraints);
    if (status.IsError()) {
        return lib::Err(DeviceError::NoMemory);
    }
    self.m_status = std::move(status.Value());

    memset(self.m_control.Data(), 0, self.m_control.Bytes());
    memset(self.m_pcm.Data(), 0, self.m_pcm.Bytes());
    memset(self.m_status.Data(), 0, self.m_status.Bytes());

    const auto started = self.m_activation.Complete();
    if (started.IsError()) {
        return lib::Err(started.Error());
    }
    if (!self.ConfigureStream()) {
        return lib::Err(DeviceError::HardwareError);
    }

    self.m_ready = true;
    audio::detail::Backend backend{};
    backend.name = "virtio-sound";
    backend.ops = &OPS;
    backend.context = &self;
    backend.info.sample_rate = SAMPLE_RATE;
    backend.info.channels = 2;
    backend.info.bits = 16;
    backend.info.capacity_frames = PCM_BYTES / 4u;
    backend.info.period_frames = PERIOD_BYTES / 4u;
    backend.info.volume = 100;
    backend.info.ready = true;
    const char label[] = "virtio-sound";
    for (std::size_t index = 0;
         index < sizeof(backend.info.name) - 1 && index < sizeof(label); ++index) {
        backend.info.name[index] = label[index];
    }
    backend.priority = 20;
    if (!audio::detail::Register(backend)) {
        return lib::Err(DeviceError::Busy);
    }

    return lib::Ok(std::move(instance.Value()));
}

VirtioSound::~VirtioSound() {
    if (m_ready) {
        Stop();
        (void)audio::detail::Unregister(this);
    }
}

bool VirtioSound::Play(const std::int16_t* pcm, std::uint32_t frames) {
    if (!m_ready || pcm == nullptr || frames == 0) {
        return false;
    }
    if (!m_started) {
        PcmHdr start{};
        start.hdr.code = R_PCM_START;
        start.stream_id = m_stream;
        if (!SendControl(&start, sizeof(start), sizeof(Header))) {
            return false;
        }
        m_started = true;
    }
    if (static_cast<std::uint64_t>(frames) * 4u + sizeof(PcmXfer) > m_pcm.Bytes()) {
        return false;
    }
    auto* base = static_cast<std::uint8_t*>(m_pcm.Data());
    const PcmXfer transfer{m_stream};
    memcpy(base, &transfer, sizeof(transfer));
    memcpy(base + sizeof(PcmXfer), pcm, static_cast<std::size_t>(frames) * 4u);
    m_pcm.PrepareForDevice();
    memset(m_status.Data(), 0, m_status.Bytes());

    const std::uint32_t pcm_bytes = frames * 4u;
    const virtio::Segment chain[3] = {
        virtio::Segment{m_pcm.Device(), sizeof(PcmXfer), false},
        virtio::Segment{m_pcm.Device() + sizeof(PcmXfer), pcm_bytes, false},
        virtio::Segment{m_status.Device(), sizeof(PcmStatus), true},
    };
    const auto written = m_tx_queue->Submit(
        lib::Span<const virtio::Segment>{chain, 3});
    if (written.IsError()) {
        Console::Printf("[audio] virtio-sound : echec tx (%s)\n",
                        dev::Describe(written.Error()));
        return false;
    }
    m_status.CompleteFromDevice();
    const auto* status = static_cast<const PcmStatus*>(m_status.Data());
    if (status->status != S_OK) {
        Console::Printf("[audio] virtio-sound : statut 0x%x, ecrit %u\n",
                        static_cast<unsigned>(status->status),
                        static_cast<unsigned>(written.Value()));
        return false;
    }
    return true;
}

void VirtioSound::Stop() {
    if (!m_ready || !m_started) {
        return;
    }
    PcmHdr stop{};
    stop.hdr.code = R_PCM_STOP;
    stop.stream_id = m_stream;
    (void)SendControl(&stop, sizeof(stop), sizeof(Header));
    m_started = false;
}

bool VirtioSound::SetVolume(std::uint32_t /*percent*/) {
    // Le périphérique QEMU n'expose pas de contrôles de volume par défaut.
    // Le gain reste donc entièrement logiciel, dans le mélangeur userland.
    return false;
}

} // namespace aura::kernel::dev
