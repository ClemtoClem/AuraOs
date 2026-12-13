#include "gfx/output.hpp"

#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::gfx {

namespace {

    // ------------------------------------------------------------------
    // Modes
    // ------------------------------------------------------------------

    void AddMode(EdidInfo& info, std::uint32_t width, std::uint32_t height, std::uint32_t refresh,
                 bool preferred) {
        if (width < 320 || height < 200 || width > 8192 || height > 8192 || refresh == 0) return;
        const VideoMode mode{static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height),
                             static_cast<std::uint16_t>(refresh > 65535 ? 65535 : refresh), preferred};
        for (std::size_t index = 0; index < info.mode_count; ++index) {
            VideoMode& known = info.modes[index];
            // Meme definition, frequence a 0,5 Hz pres : un seul mode.
            const std::int32_t delta = static_cast<std::int32_t>(known.refresh) - mode.refresh;
            if (known.width == mode.width && known.height == mode.height && delta > -50 && delta < 50) {
                known.preferred = known.preferred || preferred;
                return;
            }
        }
        if (info.mode_count < MAX_MODES) info.modes[info.mode_count++] = mode;
    }

    /// Descripteur de synchronisation detaille (18 octets).
    void ParseDetailed(EdidInfo& info, const std::uint8_t* d, bool preferred) {
        const std::uint32_t clock = static_cast<std::uint32_t>(d[0] | (d[1] << 8)) * 10000u;  // Hz
        if (clock == 0) {
            if (d[3] == 0xFC) {  // Nom du moniteur
                std::size_t length = 0;
                while (length < 13 && d[5 + length] != 0x0A && d[5 + length] != 0) {
                    info.monitor[length] = static_cast<char>(d[5 + length]);
                    ++length;
                }
                while (length > 0 && info.monitor[length - 1] == ' ') --length;
                info.monitor[length] = '\0';
            }
            return;
        }
        const std::uint32_t h_active = d[2] | ((d[4] & 0xF0u) << 4);
        const std::uint32_t h_blank = d[3] | ((d[4] & 0x0Fu) << 8);
        const std::uint32_t v_active = d[5] | ((d[7] & 0xF0u) << 4);
        const std::uint32_t v_blank = d[6] | ((d[7] & 0x0Fu) << 8);
        const std::uint64_t total = static_cast<std::uint64_t>(h_active + h_blank) * (v_active + v_blank);
        if (total == 0) return;
        if ((d[17] & 0x80u) != 0) return;  // entrelace : ignore
        const auto refresh = static_cast<std::uint32_t>((static_cast<std::uint64_t>(clock) * 100u + total / 2) / total);
        if (info.width_mm == 0) {
            info.width_mm = static_cast<std::uint16_t>(d[12] | ((d[14] & 0xF0u) << 4));
            info.height_mm = static_cast<std::uint16_t>(d[13] | ((d[14] & 0x0Fu) << 8));
        }
        AddMode(info, h_active, v_active, refresh, preferred);
    }

    struct VicMode {
        std::uint8_t vic;
        std::uint16_t width;
        std::uint16_t height;
        std::uint16_t refresh;
    };

    /// Codes CEA-861 les plus courants (modes progressifs).
    constexpr VicMode VICS[] = {
        {1, 640, 480, 6000},    {2, 720, 480, 6000},    {4, 1280, 720, 6000},
        {16, 1920, 1080, 6000}, {17, 720, 576, 5000},   {19, 1280, 720, 5000},
        {31, 1920, 1080, 5000}, {32, 1920, 1080, 2400}, {33, 1920, 1080, 2500},
        {34, 1920, 1080, 3000}, {63, 1920, 1080, 12000}, {93, 3840, 2160, 2400},
        {94, 3840, 2160, 2500}, {95, 3840, 2160, 3000}, {96, 3840, 2160, 5000},
        {97, 3840, 2160, 6000},
    };

    void ParseCea(EdidInfo& info, const std::uint8_t* block) {
        const std::uint8_t dtd_offset = block[2];
        std::size_t position = 4;
        while (position < dtd_offset && position < 127) {
            const std::uint8_t tag = static_cast<std::uint8_t>(block[position] >> 5);
            const std::uint8_t length = static_cast<std::uint8_t>(block[position] & 0x1Fu);
            const std::uint8_t* payload = block + position + 1;
            if (position + 1 + length > 127) break;
            if (tag == 2) {  // Bloc video : codes VIC
                for (std::uint8_t index = 0; index < length; ++index) {
                    const std::uint8_t vic = static_cast<std::uint8_t>(payload[index] & 0x7Fu);
                    for (const VicMode& known : VICS) {
                        if (known.vic == vic) AddMode(info, known.width, known.height, known.refresh, false);
                    }
                }
            } else if (tag == 3 && length >= 3 && payload[0] == 0x03 && payload[1] == 0x0C &&
                       payload[2] == 0x00) {
                info.hdmi = true;  // OUI 00-0C-03 : HDMI Licensing
            }
            position += 1u + length;
        }
        if (dtd_offset >= 4) {
            for (std::size_t offset = dtd_offset; offset + 18 <= 127; offset += 18) {
                if (block[offset] == 0 && block[offset + 1] == 0) break;
                ParseDetailed(info, block + offset, false);
            }
        }
    }

    void SortModes(EdidInfo& info) {
        // Prefere d'abord, puis par surface et frequence decroissantes.
        for (std::size_t i = 1; i < info.mode_count; ++i) {
            const VideoMode mode = info.modes[i];
            std::size_t j = i;
            const auto before = [](const VideoMode& a, const VideoMode& b) {
                if (a.preferred != b.preferred) return a.preferred;
                const std::uint32_t area_a = static_cast<std::uint32_t>(a.width) * a.height;
                const std::uint32_t area_b = static_cast<std::uint32_t>(b.width) * b.height;
                if (area_a != area_b) return area_a > area_b;
                return a.refresh > b.refresh;
            };
            while (j > 0 && before(mode, info.modes[j - 1])) {
                info.modes[j] = info.modes[j - 1];
                --j;
            }
            info.modes[j] = mode;
        }
    }

    // ------------------------------------------------------------------
    // Registre
    // ------------------------------------------------------------------

    constexpr std::size_t MAX_CONTROLLERS = 4;
    constinit memory::Spinlock g_lock{};
    OutputController* g_controllers[MAX_CONTROLLERS]{};
    std::uint32_t g_generation = 1;

    /// Controleur et indice local de la sortie globale `index`.
    [[nodiscard]] OutputController* Locate(std::size_t index, std::size_t& local) {
        for (OutputController* controller : g_controllers) {
            if (controller == nullptr) continue;
            const std::size_t count = controller->OutputCount();
            if (index < count) {
                local = index;
                return controller;
            }
            index -= count;
        }
        return nullptr;
    }

} /* namespace */

const char* ConnectorPrefix(ConnectorType type) {
    switch (type) {
    case ConnectorType::VGA: return "VGA";
    case ConnectorType::DVI: return "DVI-D";
    case ConnectorType::HDMIA: return "HDMI-A";
    case ConnectorType::HDMIC: return "HDMI-C";
    case ConnectorType::HDMID: return "HDMI-D";
    case ConnectorType::DisplayPort:
    case ConnectorType::MiniDisplayPort:
    case ConnectorType::UsbC: return "DP";
    case ConnectorType::EmbeddedDisplayPort: return "eDP";
    case ConnectorType::Virtual: return "Virtual";
    case ConnectorType::Unknown: break;
    }
    return "Unknown";
}

const char* ConnectorLabel(ConnectorType type) {
    switch (type) {
    case ConnectorType::VGA: return "VGA";
    case ConnectorType::DVI: return "DVI";
    case ConnectorType::HDMIA: return "HDMI standard";
    case ConnectorType::HDMIC: return "Mini-HDMI";
    case ConnectorType::HDMID: return "Micro-HDMI";
    case ConnectorType::DisplayPort: return "DisplayPort";
    case ConnectorType::MiniDisplayPort: return "Mini DisplayPort";
    case ConnectorType::EmbeddedDisplayPort: return "Ecran integre (eDP)";
    case ConnectorType::UsbC: return "DisplayPort / Thunderbolt (USB-C)";
    case ConnectorType::Virtual: return "Sortie virtuelle";
    case ConnectorType::Unknown: break;
    }
    return "Inconnu";
}

EdidInfo ParseEdid(const std::uint8_t* data, std::size_t size) {
    EdidInfo info{};
    static constexpr std::uint8_t HEADER[8] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
    if (data == nullptr || size < 128) return info;
    for (std::size_t index = 0; index < 8; ++index) {
        if (data[index] != HEADER[index]) return info;
    }
    std::uint8_t sum = 0;
    for (std::size_t index = 0; index < 128; ++index) sum = static_cast<std::uint8_t>(sum + data[index]);
    if (sum != 0) return info;
    info.valid = true;

    const std::uint16_t maker = static_cast<std::uint16_t>((data[8] << 8) | data[9]);
    info.vendor[0] = static_cast<char>('@' + ((maker >> 10) & 0x1F));
    info.vendor[1] = static_cast<char>('@' + ((maker >> 5) & 0x1F));
    info.vendor[2] = static_cast<char>('@' + (maker & 0x1F));
    info.product = static_cast<std::uint16_t>(data[10] | (data[11] << 8));
    info.digital = (data[20] & 0x80u) != 0;

    // Descripteurs detailles : le premier est le mode prefere.
    for (std::size_t slot = 0; slot < 4; ++slot) {
        ParseDetailed(info, data + 54 + slot * 18, slot == 0);
    }
    if (data[21] != 0 && data[22] != 0) {
        info.width_mm = static_cast<std::uint16_t>(data[21] * 10);
        info.height_mm = static_cast<std::uint16_t>(data[22] * 10);
    }

    // Synchronisations etablies.
    struct Established {
        std::uint8_t byte;
        std::uint8_t bit;
        std::uint16_t width;
        std::uint16_t height;
        std::uint16_t refresh;
    };
    static constexpr Established ESTABLISHED[] = {
        {35, 5, 640, 480, 6000},  {35, 2, 640, 480, 7500},  {35, 0, 800, 600, 6000},
        {36, 6, 800, 600, 7500},  {36, 3, 1024, 768, 6000}, {36, 1, 1024, 768, 7500},
        {36, 0, 1280, 1024, 7500},
    };
    for (const Established& timing : ESTABLISHED) {
        if ((data[timing.byte] & (1u << timing.bit)) != 0) {
            AddMode(info, timing.width, timing.height, timing.refresh, false);
        }
    }

    // Synchronisations standard : largeur et rapport d'aspect.
    for (std::size_t slot = 0; slot < 8; ++slot) {
        const std::uint8_t first = data[38 + slot * 2];
        const std::uint8_t second = data[39 + slot * 2];
        if (first == 0x01 && second == 0x01) continue;
        if (first == 0) continue;
        const std::uint32_t width = (first + 31u) * 8u;
        std::uint32_t height = 0;
        switch (second >> 6) {
        case 0: height = (width * 10) / 16; break;
        case 1: height = (width * 3) / 4; break;
        case 2: height = (width * 4) / 5; break;
        default: height = (width * 9) / 16; break;
        }
        AddMode(info, width, height, ((second & 0x3Fu) + 60u) * 100u, false);
    }

    // Extensions CEA-861 (HDMI).
    const std::size_t extensions = data[126];
    for (std::size_t block = 1; block <= extensions && (block + 1) * 128 <= size; ++block) {
        const std::uint8_t* extension = data + block * 128;
        if (extension[0] == 0x02) ParseCea(info, extension);
    }
    SortModes(info);
    return info;
}

bool RegisterController(OutputController& controller) {
    {
        const memory::LockGuard guard(g_lock);
        bool placed = false;
        for (OutputController*& slot : g_controllers) {
            if (slot == nullptr) {
                slot = &controller;
                placed = true;
                break;
            }
        }
        if (!placed) return false;
    }
    OutputsChanged();
    return true;
}

void UnregisterController(OutputController& controller) {
    {
        const memory::LockGuard guard(g_lock);
        for (OutputController*& slot : g_controllers) {
            if (slot == &controller) slot = nullptr;
        }
    }
    OutputsChanged();
}

void OutputsChanged() {
    __atomic_fetch_add(&g_generation, 1u, __ATOMIC_ACQ_REL);
}

std::uint32_t OutputGeneration() {
    return __atomic_load_n(&g_generation, __ATOMIC_ACQUIRE);
}

std::size_t OutputCount() {
    const memory::LockGuard guard(g_lock);
    std::size_t count = 0;
    for (OutputController* controller : g_controllers) {
        if (controller != nullptr) count += controller->OutputCount();
    }
    return count < MAX_OUTPUTS ? count : MAX_OUTPUTS;
}

bool OutputAt(std::size_t index, OutputInfo& info) {
    const memory::LockGuard guard(g_lock);
    std::size_t local = 0;
    OutputController* controller = Locate(index, local);
    if (controller == nullptr) return false;
    info = OutputInfo{};
    controller->Describe(local, info);
    info.type = controller->Type(local);

    // Nom KMS : prefixe du type et rang parmi les sorties de meme prefixe.
    const char* prefix = ConnectorPrefix(info.type);
    std::size_t rank = 1;
    for (std::size_t other = 0; other < index; ++other) {
        std::size_t other_local = 0;
        OutputController* owner = Locate(other, other_local);
        if (owner != nullptr && ConnectorPrefix(owner->Type(other_local))[0] == prefix[0] &&
            ConnectorPrefix(owner->Type(other_local))[1] == prefix[1]) {
            const char* a = ConnectorPrefix(owner->Type(other_local));
            std::size_t k = 0;
            while (a[k] != '\0' && a[k] == prefix[k]) ++k;
            if (a[k] == '\0' && prefix[k] == '\0') ++rank;
        }
    }
    std::size_t length = 0;
    while (prefix[length] != '\0' && length < sizeof(info.name) - 4) {
        info.name[length] = prefix[length];
        ++length;
    }
    info.name[length++] = '-';
    if (rank >= 10) info.name[length++] = static_cast<char>('0' + rank / 10);
    info.name[length++] = static_cast<char>('0' + rank % 10);
    info.name[length] = '\0';
    return true;
}

bool ConfigureOutputs(const DisplayConfiguration& configuration) {
    const memory::LockGuard guard(g_lock);
    bool ok = true;
    std::size_t base = 0;
    for (OutputController* controller : g_controllers) {
        if (controller == nullptr) continue;
        const std::size_t count = controller->OutputCount();
        OutputRequest local[MAX_OUTPUTS]{};
        std::size_t used = 0;
        for (std::size_t index = 0; index < configuration.count && index < MAX_OUTPUTS; ++index) {
            const OutputRequest& request = configuration.outputs[index];
            if (request.output >= base && request.output < base + count) {
                local[used] = request;
                local[used].output = static_cast<std::uint8_t>(request.output - base);
                ++used;
            }
        }
        if (used != 0) ok = controller->Configure(local, used) && ok;
        base += count;
    }
    return ok;
}

} /* namespace aura::kernel::gfx */
