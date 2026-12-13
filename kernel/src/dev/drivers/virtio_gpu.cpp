#include "dev/drivers/virtio_gpu.hpp"

#include "gfx/framebuffer.hpp"
#include "kernel/console.hpp"
#include "kernel/memory.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/vmm/page_table.hpp"

namespace aura::kernel::dev {

namespace {

    // --- Commandes et reponses (§5.7.6.7) ---
    constexpr std::uint32_t CMD_GET_DISPLAY_INFO = 0x0100;
    constexpr std::uint32_t CMD_RESOURCE_CREATE_2D = 0x0101;
    constexpr std::uint32_t CMD_RESOURCE_UNREF = 0x0102;
    constexpr std::uint32_t CMD_SET_SCANOUT = 0x0103;
    constexpr std::uint32_t CMD_RESOURCE_FLUSH = 0x0104;
    constexpr std::uint32_t CMD_TRANSFER_TO_HOST_2D = 0x0105;
    constexpr std::uint32_t CMD_RESOURCE_ATTACH_BACKING = 0x0106;
    constexpr std::uint32_t CMD_GET_EDID = 0x010A;
    constexpr std::uint32_t RESP_OK_EDID = 0x1104;
    constexpr std::uint64_t FEATURE_EDID = 1ull << 1;
    constexpr std::uint32_t CFG_NUM_SCANOUTS = 8;
    constexpr std::uint32_t RESP_OK_NODATA = 0x1100;
    constexpr std::uint32_t RESP_OK_DISPLAY_INFO = 0x1101;

    constexpr std::uint32_t FORMAT_B8G8R8X8 = 2;  // octets B,G,R,X : un mot XRGB
    constexpr std::uint32_t MAX_SCANOUTS = 16;

    // --- Configuration (§5.7.4) ---
    constexpr std::uint32_t CFG_EVENTS_READ = 0;
    constexpr std::uint32_t CFG_EVENTS_CLEAR = 4;
    constexpr std::uint32_t EVENT_DISPLAY = 1;

    struct Header {
        std::uint32_t type = 0;
        std::uint32_t flags = 0;
        std::uint64_t fence = 0;
        std::uint32_t context = 0;
        std::uint8_t ring = 0;
        std::uint8_t padding[3]{};
    };
    static_assert(sizeof(Header) == 24);

    struct Rect {
        std::uint32_t x = 0;
        std::uint32_t y = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };

    struct DisplayInfoResponse {
        Header header;
        struct {
            Rect rect;
            std::uint32_t enabled;
            std::uint32_t flags;
        } modes[MAX_SCANOUTS];
    };

    struct EdidRequest {
        Header header;
        std::uint32_t scanout;
        std::uint32_t padding;
    };

    struct EdidResponse {
        Header header;
        std::uint32_t size;
        std::uint32_t padding;
        std::uint8_t edid[1024];
    };

    /// Modes proposes a une sortie sans EDID, en plus de sa taille preferee.
    constexpr std::uint16_t FALLBACK_MODES[][2] = {
        {1920, 1080}, {1680, 1050}, {1600, 900}, {1440, 900}, {1366, 768},
        {1280, 1024}, {1280, 800},  {1280, 720}, {1024, 768}, {800, 600},
    };

    struct CreateResource {
        Header header;
        std::uint32_t resource;
        std::uint32_t format;
        std::uint32_t width;
        std::uint32_t height;
    };

    struct UnrefResource {
        Header header;
        std::uint32_t resource;
        std::uint32_t padding;
    };

    struct SetScanout {
        Header header;
        Rect rect;
        std::uint32_t scanout;
        std::uint32_t resource;
    };

    struct FlushResource {
        Header header;
        Rect rect;
        std::uint32_t resource;
        std::uint32_t padding;
    };

    struct TransferToHost {
        Header header;
        Rect rect;
        std::uint64_t offset;
        std::uint32_t resource;
        std::uint32_t padding;
    };

    struct AttachBacking {
        Header header;
        std::uint32_t resource;
        std::uint32_t entries;
        std::uint64_t address;
        std::uint32_t length;
        std::uint32_t padding;
    };

    // Surface de balayage : reserve statique de l'image noyau. L'image est
    // chargee d'un seul tenant et projetee a l'identite : la reserve est donc
    // physiquement contigue, ce qu'aucune allocation DMA (4 Mio au plus)
    // n'offre a cette taille.
    alignas(4096) std::uint32_t g_scanout[VirtioGpu::MAX_PIXELS];

    template <typename T>
    [[nodiscard]] T Request(std::uint32_t type) {
        T request{};
        request.header.type = type;
        return request;
    }

} /* namespace */

DeviceResult<lib::Box<VirtioGpu>> VirtioGpu::Create(Device& device) {
    virtio::Transport* transport = virtio::TransportOf(device);
    if (transport == nullptr) {
        return lib::Err(DeviceError::NotSupported);
    }
    if (!memory::Dma().IsReady()) {
        return lib::Err(DeviceError::ProbeDeferred);
    }
    // La reserve n'est pas traduite par une IOMMU : sous IOMMU, le
    // peripherique ne pourrait pas l'atteindre. On laisse alors l'affichage
    // du chargeur en place.
    if (memory::Dma().KernelDomain() != nullptr) {
        return lib::Err(DeviceError::NotSupported);
    }

    auto instance = lib::Box<VirtioGpu>::TryMake(*transport);
    if (instance.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }
    VirtioGpu& self = *instance.Value();

    auto dma = virtio::DmaAccess::Enable(*transport);
    if (dma.IsError()) {
        return lib::Err(dma.Error());
    }
    self.m_dma = std::move(dma.Value());

    auto activation = virtio::Activation::Begin(*transport, FEATURE_EDID);
    if (activation.IsError()) {
        return lib::Err(activation.Error());
    }
    self.m_activation = std::move(activation.Value());
    self.m_edid = self.m_activation.Has(FEATURE_EDID);
    const std::uint32_t scanouts = transport->ReadConfig32(CFG_NUM_SCANOUTS);
    self.m_scanouts = scanouts == 0 ? 1 : (scanouts > MAX_SCANOUTS ? MAX_SCANOUTS : scanouts);

    auto control = virtio::Virtqueue::Create(*transport, 0);
    if (control.IsError()) {
        return lib::Err(control.Error());
    }
    self.m_control = std::move(control.Value());

    memory::DmaConstraints to_device{};
    to_device.direction = memory::DmaDirection::ToDevice;
    auto request = memory::Dma().Allocate(memory::Page::SIZE, to_device);
    memory::DmaConstraints from_device{};
    from_device.direction = memory::DmaDirection::FromDevice;
    auto response = memory::Dma().Allocate(memory::Page::SIZE, from_device);
    if (request.IsError() || response.IsError()) {
        return lib::Err(DeviceError::NoMemory);
    }
    self.m_request = std::move(request.Value());
    self.m_response = std::move(response.Value());

    const auto started = self.m_activation.Complete();
    if (started.IsError()) {
        return lib::Err(started.Error());
    }

    // Un evenement deja pose avant la mise en service est perime.
    self.m_transport->WriteConfig32(CFG_EVENTS_CLEAR, EVENT_DISPLAY);
    {
        const memory::LockGuard guard(self.m_lock);
        (void)self.QueryDisplays();
        // Configuration de depart : la premiere sortie connectee a sa taille
        // preferee. Le serveur d'affichage appliquera ensuite la sienne.
        gfx::OutputRequest initial{};
        for (std::size_t index = 0; index < self.m_scanouts; ++index) {
            if (!self.m_outputs[index].connected) continue;
            initial.output = static_cast<std::uint8_t>(index);
            initial.enabled = true;
            initial.mode = gfx::VideoMode{static_cast<std::uint16_t>(self.m_outputs[index].preferred_width),
                                          static_cast<std::uint16_t>(self.m_outputs[index].preferred_height),
                                          6000, true};
            break;
        }
        if (!initial.enabled) {
            initial.enabled = true;
            initial.mode = gfx::VideoMode{DEFAULT_WIDTH, DEFAULT_HEIGHT, 6000, true};
        }
        if (!self.Apply(&initial, 1)) {
            return lib::Err(DeviceError::HardwareError);
        }
    }
    self.m_registered = gfx::RegisterController(self);
    Console::Printf("[gfx] virtio-gpu : %u sortie(s), %ux%u, EDID %s\n",
                    static_cast<unsigned>(self.m_scanouts), static_cast<unsigned>(self.m_width),
                    static_cast<unsigned>(self.m_height), self.m_edid ? "oui" : "non");
    return lib::Ok(std::move(instance.Value()));
}

VirtioGpu::~VirtioGpu() {
    if (m_registered) gfx::UnregisterController(*this);
    gfx::Screen().SetPlanes(nullptr, 0);
    // La surface reste projetee mais n'est plus recopiee : on retire le
    // backend pour qu'aucun vidage ne vise un pilote detruit.
    (void)gfx::Screen().Adopt(g_scanout, m_width == 0 ? 1 : m_width, m_height == 0 ? 1 : m_height,
                              (m_width == 0 ? 1 : m_width) * 4u, gfx::DisplayBackend{});
}

bool VirtioGpu::Command(const void* request, std::uint32_t request_size,
                        std::uint32_t response_size, std::uint32_t expected) {
    if (m_failed) return false;
    memcpy(m_request.Data(), request, request_size);
    memset(m_response.Data(), 0, response_size);
    m_request.PrepareForDevice();
    m_response.PrepareForDevice();
    const virtio::Segment chain[2] = {
        {m_request.Device(), request_size, false},
        {m_response.Device(), response_size, true},
    };
    const auto written = m_control->Submit(lib::Span<const virtio::Segment>{chain, 2});
    if (written.IsError()) {
        // Une file qui ne repond plus ne repondra pas davantage : on cesse de
        // la solliciter plutot que d'attendre a chaque image.
        m_failed = true;
        return false;
    }
    m_response.CompleteFromDevice();
    const auto* header = static_cast<const Header*>(m_response.Data());
    return header->type == expected;
}

bool VirtioGpu::QueryDisplays() {
    Header request{};
    request.type = CMD_GET_DISPLAY_INFO;
    if (!Command(&request, sizeof(request), sizeof(DisplayInfoResponse), RESP_OK_DISPLAY_INFO)) {
        return false;
    }
    const auto* info = static_cast<const DisplayInfoResponse*>(m_response.Data());
    Scanout fresh[MAX_SCANOUTS]{};
    for (std::size_t index = 0; index < m_scanouts; ++index) {
        fresh[index].connected = info->modes[index].enabled != 0 && info->modes[index].rect.width != 0;
        fresh[index].preferred_width = info->modes[index].rect.width;
        fresh[index].preferred_height = info->modes[index].rect.height;
    }
    for (std::size_t index = 0; index < m_scanouts; ++index) {
        m_outputs[index].connected = fresh[index].connected;
        m_outputs[index].preferred_width = fresh[index].preferred_width;
        m_outputs[index].preferred_height = fresh[index].preferred_height;
        ReadEdid(index);
    }
    return true;
}

void VirtioGpu::ReadEdid(std::size_t index) {
    Scanout& output = m_outputs[index];
    output.edid = gfx::EdidInfo{};
    if (!output.connected) return;
    if (m_edid) {
        EdidRequest request{};
        request.header.type = CMD_GET_EDID;
        request.scanout = static_cast<std::uint32_t>(index);
        if (Command(&request, sizeof(request), sizeof(EdidResponse), RESP_OK_EDID)) {
            const auto* response = static_cast<const EdidResponse*>(m_response.Data());
            const std::size_t size = response->size < sizeof(response->edid) ? response->size
                                                                              : sizeof(response->edid);
            output.edid = gfx::ParseEdid(response->edid, size);
        }
    }
    // La taille annoncee par l'hote (fenetre) est la preferee, EDID ou non.
    gfx::EdidInfo& edid = output.edid;
    for (std::size_t mode = 0; mode < edid.mode_count; ++mode) edid.modes[mode].preferred = false;
    gfx::VideoMode preferred{static_cast<std::uint16_t>(output.preferred_width),
                             static_cast<std::uint16_t>(output.preferred_height), 6000, true};
    bool found = false;
    for (std::size_t mode = 0; mode < edid.mode_count; ++mode) {
        if (edid.modes[mode].width == preferred.width && edid.modes[mode].height == preferred.height) {
            edid.modes[mode].preferred = true;
            found = true;
            // Le mode prefere passe en tete de liste.
            const gfx::VideoMode chosen = edid.modes[mode];
            for (std::size_t move = mode; move > 0; --move) edid.modes[move] = edid.modes[move - 1];
            edid.modes[0] = chosen;
            break;
        }
    }
    if (!found && edid.mode_count < gfx::MAX_MODES) {
        for (std::size_t move = edid.mode_count; move > 0; --move) edid.modes[move] = edid.modes[move - 1];
        edid.modes[0] = preferred;
        ++edid.mode_count;
    }
    if (!edid.valid) {
        for (const auto& fallback : FALLBACK_MODES) {
            if (edid.mode_count >= gfx::MAX_MODES) break;
            if (fallback[0] == preferred.width && fallback[1] == preferred.height) continue;
            edid.modes[edid.mode_count++] = gfx::VideoMode{fallback[0], fallback[1], 6000, false};
        }
        const char vendor[] = "QMU";
        const char monitor[] = "Ecran virtuel";
        for (std::size_t c = 0; c < sizeof(vendor); ++c) edid.vendor[c] = vendor[c];
        for (std::size_t c = 0; c < sizeof(monitor); ++c) edid.monitor[c] = monitor[c];
    }
}

void VirtioGpu::Describe(std::size_t index, gfx::OutputInfo& info) {
    const memory::LockGuard guard(m_lock);
    if (index >= m_scanouts) return;
    const Scanout& output = m_outputs[index];
    info.connected = output.connected;
    info.enabled = output.enabled;
    info.current = output.mode;
    info.x = output.x;
    info.y = output.y;
    info.rotation = output.rotation;
    info.edid = output.edid;
}

bool VirtioGpu::Configure(const gfx::OutputRequest* requests, std::size_t count) {
    const memory::LockGuard guard(m_lock);
    return Apply(requests, count);
}

bool VirtioGpu::Apply(const gfx::OutputRequest* requests, std::size_t count) {
    // Surface commune : le rectangle englobant de toutes les sorties actives.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool any = false;
    for (std::size_t index = 0; index < count; ++index) {
        const gfx::OutputRequest& request = requests[index];
        if (!request.enabled || request.output >= m_scanouts || request.x < 0 || request.y < 0) continue;
        const std::uint32_t right = static_cast<std::uint32_t>(request.x) + request.mode.width;
        const std::uint32_t bottom = static_cast<std::uint32_t>(request.y) + request.mode.height;
        if (right > width) width = right;
        if (bottom > height) height = bottom;
        any = true;
    }
    if (!any) return false;
    if (static_cast<std::uint64_t>(width) * height > MAX_PIXELS) return false;
    if (!SetupScanout(width, height)) return false;
    if (width != m_width || height != m_height) return false;  // reduite : refusee

    gfx::Plane planes[gfx::MAX_PLANES]{};
    std::size_t plane_count = 0;
    for (std::size_t output = 0; output < m_scanouts && output < MAX_SCANOUTS; ++output) {
        const gfx::OutputRequest* request = nullptr;
        for (std::size_t index = 0; index < count; ++index) {
            if (requests[index].output == output && requests[index].enabled) request = &requests[index];
        }
        Scanout& state = m_outputs[output];
        // Une sortie sans demande est eteinte (ressource 0).
        if (request != nullptr) {
            QueueScanout(output, static_cast<std::uint32_t>(request->x),
                         static_cast<std::uint32_t>(request->y), request->mode.width,
                         request->mode.height, m_resource);
        } else {
            QueueScanout(output, 0, 0, 0, 0, 0);
        }
        if (m_failed) return false;
        state.enabled = request != nullptr;
        if (request == nullptr) continue;
        state.mode = request->mode;
        state.x = request->x;
        state.y = request->y;
        state.rotation = request->rotation;
        if (request->source_width > 0 && request->source_height > 0 && plane_count < gfx::MAX_PLANES) {
            gfx::Plane& plane = planes[plane_count++];
            plane.source_x = request->source_x;
            plane.source_y = request->source_y;
            plane.source_width = request->source_width;
            plane.source_height = request->source_height;
            plane.x = static_cast<std::uint32_t>(request->x);
            plane.y = static_cast<std::uint32_t>(request->y);
            plane.width = request->mode.width;
            plane.height = request->mode.height;
            plane.rotation = static_cast<std::uint8_t>(request->rotation);
        }
    }
    // Meme ressource : rien a attendre, les sorties changent tout de suite.
    if (!m_switch_pending) CommitScanouts();
    gfx::Screen().SetPlanes(planes, plane_count);
    gfx::OutputsChanged();
    return !m_failed;
}

void VirtioGpu::QueueScanout(std::size_t output, std::uint32_t x, std::uint32_t y,
                             std::uint32_t width, std::uint32_t height, std::uint32_t resource) {
    if (output >= MAX_SCANOUTS) return;
    m_pending[output] = PendingScanout{true, x, y, width, height, resource};
}

void VirtioGpu::CommitScanouts() {
    for (std::size_t output = 0; output < m_scanouts && output < MAX_SCANOUTS; ++output) {
        PendingScanout& pending = m_pending[output];
        if (!pending.queued) continue;
        pending.queued = false;
        auto scanout = Request<SetScanout>(CMD_SET_SCANOUT);
        scanout.scanout = static_cast<std::uint32_t>(output);
        scanout.rect = Rect{pending.x, pending.y, pending.width, pending.height};
        scanout.resource = pending.resource;
        (void)Command(&scanout, sizeof(scanout), sizeof(Header), RESP_OK_NODATA);
    }
    m_switch_pending = false;
    // Plus aucune sortie ne l'affiche : l'ancienne ressource peut partir.
    if (m_retired != 0) {
        auto unref = Request<UnrefResource>(CMD_RESOURCE_UNREF);
        unref.resource = m_retired;
        (void)Command(&unref, sizeof(unref), sizeof(Header), RESP_OK_NODATA);
        m_retired = 0;
    }
}

bool VirtioGpu::SetupScanout(std::uint32_t width, std::uint32_t height) {
    if (width < 320) width = 320;
    if (height < 200) height = 200;
    // Trop grand pour la reserve : on reduit en gardant le rapport d'aspect,
    // l'hote agrandira l'image dans sa fenetre.
    while (static_cast<std::uint64_t>(width) * height > MAX_PIXELS) {
        width = (width * 15u) / 16u;
        height = (height * 15u) / 16u;
    }
    width &= ~1u;
    if (width == m_width && height == m_height && m_resource != 0) {
        return true;
    }

    const std::uint32_t resource = m_next_resource++;
    auto create = Request<CreateResource>(CMD_RESOURCE_CREATE_2D);
    create.resource = resource;
    create.format = FORMAT_B8G8R8X8;
    create.width = width;
    create.height = height;
    if (!Command(&create, sizeof(create), sizeof(Header), RESP_OK_NODATA)) return false;

    const std::uint32_t bytes = width * height * 4u;
    memset(g_scanout, 0, bytes);
    auto attach = Request<AttachBacking>(CMD_RESOURCE_ATTACH_BACKING);
    attach.resource = resource;
    attach.entries = 1;
    attach.address = reinterpret_cast<std::uintptr_t>(g_scanout) - arch::Memory::DIRECT_MAP_BASE;
    attach.length = bytes;
    if (!Command(&attach, sizeof(attach), sizeof(Header), RESP_OK_NODATA)) return false;

    // Les sorties actives passeront sur la nouvelle ressource a son premier
    // vidage (voir `m_switch_pending`) ; l'ancienne reste affichee d'ici la.
    for (std::size_t output = 0; output < m_scanouts; ++output) {
        if (!m_outputs[output].enabled && output != 0) continue;
        QueueScanout(output, 0, 0,
                     width < m_outputs[output].mode.width || m_outputs[output].mode.width == 0
                         ? width : m_outputs[output].mode.width,
                     height < m_outputs[output].mode.height || m_outputs[output].mode.height == 0
                         ? height : m_outputs[output].mode.height,
                     resource);
    }
    const bool first = m_resource == 0;
    if (m_resource != 0) {
        if (m_retired == 0) {
            m_retired = m_resource;  // celle qui est a l'ecran
        } else {
            // Deux changements sans image entre eux : l'intermediaire n'a
            // jamais ete affichee.
            auto unref = Request<UnrefResource>(CMD_RESOURCE_UNREF);
            unref.resource = m_resource;
            (void)Command(&unref, sizeof(unref), sizeof(Header), RESP_OK_NODATA);
        }
    }
    m_switch_pending = true;
    m_resource = resource;
    m_width = width;
    m_height = height;

    gfx::DisplayBackend backend{};
    backend.context = this;
    backend.flush = &VirtioGpu::FlushThunk;
    backend.poll = &VirtioGpu::PollThunk;
    backend.resize = &VirtioGpu::ResizeThunk;
    gfx::Screen().SetPlanes(nullptr, 0);
    // Pendant l'amorcage, l'ecran de demarrage se redessine dans `Adopt`.
    (void)gfx::Screen().Adopt(g_scanout, width, height, width * 4u, backend);
    // Premiere ressource : rien a preserver, elle remplace tout de suite le
    // framebuffer du chargeur. Sinon, le prochain vidage fera la bascule.
    if (first) FlushRect(0, 0, width, height);
    return true;
}

void VirtioGpu::FlushRect(std::uint32_t x, std::uint32_t y, std::uint32_t width,
                          std::uint32_t height) {
    if (m_resource == 0 || x >= m_width || y >= m_height) return;
    if (width > m_width - x) width = m_width - x;
    if (height > m_height - y) height = m_height - y;
    // Bascule en attente : toute la nouvelle ressource part avant que les
    // sorties ne la montrent, pas seulement le rectangle demande.
    if (m_switch_pending) {
        x = 0;
        y = 0;
        width = m_width;
        height = m_height;
    }
    memory::Fence();
    auto transfer = Request<TransferToHost>(CMD_TRANSFER_TO_HOST_2D);
    transfer.rect = Rect{x, y, width, height};
    transfer.offset = (static_cast<std::uint64_t>(y) * m_width + x) * 4u;
    transfer.resource = m_resource;
    if (!Command(&transfer, sizeof(transfer), sizeof(Header), RESP_OK_NODATA)) return;
    if (m_switch_pending) CommitScanouts();
    auto flush = Request<FlushResource>(CMD_RESOURCE_FLUSH);
    flush.rect = Rect{x, y, width, height};
    flush.resource = m_resource;
    (void)Command(&flush, sizeof(flush), sizeof(Header), RESP_OK_NODATA);
}

void VirtioGpu::Poll() {
    const memory::LockGuard guard(m_lock);
    if ((m_transport->ReadConfig32(CFG_EVENTS_READ) & EVENT_DISPLAY) == 0) return;
    m_transport->WriteConfig32(CFG_EVENTS_CLEAR, EVENT_DISPLAY);
    // Fenetre redimensionnee, ecran branche ou debranche : on met a jour
    // l'etat des sorties et on le signale. C'est au serveur d'affichage de
    // choisir la nouvelle configuration (taille preferee, ou celle imposee).
    if (QueryDisplays()) gfx::OutputsChanged();
}

void VirtioGpu::FlushThunk(void* context, std::uint32_t x, std::uint32_t y, std::uint32_t width,
                           std::uint32_t height) {
    auto* self = static_cast<VirtioGpu*>(context);
    const memory::LockGuard guard(self->m_lock);
    self->FlushRect(x, y, width, height);
}

void VirtioGpu::PollThunk(void* context) {
    static_cast<VirtioGpu*>(context)->Poll();
}

bool VirtioGpu::ResizeThunk(void* context, std::uint32_t width, std::uint32_t height) {
    auto* self = static_cast<VirtioGpu*>(context);
    const memory::LockGuard guard(self->m_lock);
    gfx::OutputRequest request{};
    request.enabled = true;
    request.mode = gfx::VideoMode{static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height), 6000, false};
    return self->Apply(&request, 1);
}

} // namespace aura::kernel::dev
