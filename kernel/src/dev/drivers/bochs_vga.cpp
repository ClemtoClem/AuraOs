#include "dev/drivers/bochs_vga.hpp"

#include "dev/drivers/pci_host.hpp"
#include "gfx/framebuffer.hpp"
#include "kernel/console.hpp"

namespace aura::kernel::dev {

namespace {

    constexpr std::uint32_t EDID_OFFSET = 0x000;
    constexpr std::uint32_t EDID_SIZE = 0x400;

    constexpr std::uint16_t FALLBACK_MODES[][2] = {
        {1920, 1080}, {1600, 900}, {1440, 900}, {1366, 768}, {1280, 1024},
        {1280, 800},  {1280, 720}, {1024, 768}, {800, 600},  {640, 480},
    };

} /* namespace */

DeviceResult<lib::Box<BochsVga>> BochsVga::Create(Device& device) {
    const pci::PciDevice* function = PciFunction(device);
    if (function == nullptr) {
        return lib::Err(DeviceError::NotSupported);
    }
    auto instance = lib::Box<BochsVga>::TryMake();
    if (instance.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }
    BochsVga& self = *instance.Value();

    const pci::PciBar& bar = function->bars[2];
    if (bar.IsMemory() && bar.base != 0 && bar.size >= 0x600) {
        auto region = memory::MapDevice(memory::PhysicalAddress{bar.base}, 0x1000 < bar.size ? 0x1000 : bar.size,
                                        "bochs-vga-mmio");
        if (region.IsOk()) self.m_mmio = std::move(region.Value());
    }
    if (self.m_mmio.IsValid()) {
        std::uint8_t edid[EDID_SIZE]{};
        for (std::uint32_t offset = 0; offset < EDID_SIZE; ++offset) {
            edid[offset] = self.m_mmio.At<std::uint8_t>(EDID_OFFSET + offset).Read();
        }
        self.m_edid = gfx::ParseEdid(edid, EDID_SIZE);
    }
    if (!self.m_edid.valid) {
        for (const auto& mode : FALLBACK_MODES) {
            self.m_edid.modes[self.m_edid.mode_count++] = gfx::VideoMode{mode[0], mode[1], 6000, false};
        }
        self.m_edid.modes[0].preferred = true;
    }
    self.m_registered = gfx::RegisterController(self);
    Console::Printf("[gfx] VGA-1 : carte Bochs, EDID %s%s%s, %u modes\n",
                    self.m_edid.valid ? "lu (" : "absent", self.m_edid.valid ? self.m_edid.monitor : "",
                    self.m_edid.valid ? ")" : "", static_cast<unsigned>(self.m_edid.mode_count));
    return lib::Ok(std::move(instance.Value()));
}

BochsVga::~BochsVga() {
    if (m_registered) gfx::UnregisterController(*this);
}

void BochsVga::Describe(std::size_t index, gfx::OutputInfo& info) {
    if (index != 0) return;
    const gfx::DisplayInfo& screen = gfx::Screen().Info();
    // L'ecran emule est toujours branche ; la surface du chargeur est la
    // sienne tant qu'aucun autre controleur ne l'a adoptee.
    info.connected = true;
    info.enabled = screen.ready && !gfx::Screen().HasBackend();
    info.current = gfx::VideoMode{static_cast<std::uint16_t>(screen.width),
                                  static_cast<std::uint16_t>(screen.height), 6000, false};
    info.rotation = m_rotation;
    info.edid = m_edid;
}

bool BochsVga::SetMode(std::uint32_t width, std::uint32_t height) {
    const gfx::DisplayInfo& screen = gfx::Screen().Info();
    if (screen.width == width && screen.height == height) return true;
    // Le framebuffer reprogramme le controleur (registres VBE) et met a jour
    // sa geometrie dans la projection existante.
    return gfx::Screen().SetMode(width, height, 32).IsOk();
}

bool BochsVga::Configure(const gfx::OutputRequest* requests, std::size_t count) {
    if (gfx::Screen().HasBackend()) return false;  // la surface appartient a un autre pilote
    for (std::size_t index = 0; index < count; ++index) {
        const gfx::OutputRequest& request = requests[index];
        if (request.output != 0 || !request.enabled) continue;
        if (!SetMode(request.mode.width, request.mode.height)) return false;
        m_rotation = request.rotation;
        const gfx::DisplayInfo& screen = gfx::Screen().Info();
        if (request.source_width > 0 && request.source_height > 0) {
            gfx::Plane plane{};
            plane.source_x = request.source_x;
            plane.source_y = request.source_y;
            plane.source_width = request.source_width;
            plane.source_height = request.source_height;
            plane.width = screen.width;
            plane.height = screen.height;
            plane.rotation = static_cast<std::uint8_t>(request.rotation);
            gfx::Screen().SetPlanes(&plane, 1);
        } else {
            gfx::Screen().SetPlanes(nullptr, 0);
        }
        gfx::OutputsChanged();
        return true;
    }
    return false;
}

} // namespace aura::kernel::dev
