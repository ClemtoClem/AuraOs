#include "audio/backend.hpp"

#include <new>
#include <utility>

#include "hal/cpu.hpp"
#include "kernel/memory.hpp"
#include "memory/dma/dma_allocator.hpp"
#include "memory/mmio/mmio_mapping.hpp"

#if defined(ARCH_X86_64)
#include "dev/pci/pci.hpp"
#endif

namespace aura::kernel::audio::detail {

#if defined(ARCH_X86_64)

namespace {

    constexpr std::uint32_t SAMPLE_RATE = 48'000;
    constexpr std::uint32_t PCM_BYTES   = 256u * 1024u;
    constexpr std::size_t   MAX_BDL     = 256;

    // Registres du contrôleur (Intel HDA 1.0a, §3.3).
    constexpr std::uint32_t REG_GCAP       = 0x00;
    constexpr std::uint32_t REG_GCTL       = 0x08;
    constexpr std::uint32_t REG_STATESTS   = 0x0E;
    constexpr std::uint32_t REG_CORBLBASE  = 0x40;
    constexpr std::uint32_t REG_CORBUBASE  = 0x44;
    constexpr std::uint32_t REG_CORBWP     = 0x48;
    constexpr std::uint32_t REG_CORBRP     = 0x4A;
    constexpr std::uint32_t REG_CORBCTL    = 0x4C;
    constexpr std::uint32_t REG_CORBSIZE   = 0x4E;
    constexpr std::uint32_t REG_RIRBLBASE  = 0x50;
    constexpr std::uint32_t REG_RIRBUBASE  = 0x54;
    constexpr std::uint32_t REG_RIRBWP     = 0x58;
    constexpr std::uint32_t REG_RINTCNT    = 0x5A;
    constexpr std::uint32_t REG_RIRBCTL    = 0x5C;
    constexpr std::uint32_t REG_RIRBSIZE   = 0x5E;

    constexpr std::uint32_t SD_BASE    = 0x80;
    constexpr std::uint32_t SD_STRIDE  = 0x20;
    constexpr std::uint32_t SD_CTL     = 0x00;
    constexpr std::uint32_t SD_STS     = 0x03;
    constexpr std::uint32_t SD_LPIB    = 0x04;
    constexpr std::uint32_t SD_CBL     = 0x08;
    constexpr std::uint32_t SD_LVI     = 0x0C;
    constexpr std::uint32_t SD_FMT     = 0x12;
    constexpr std::uint32_t SD_BDLPL   = 0x18;
    constexpr std::uint32_t SD_BDLPU   = 0x1C;

    // Verbes HDA (§7.3).
    constexpr std::uint16_t VERB_GET_PARAM        = 0xF00;
    constexpr std::uint16_t VERB_GET_CONN_LIST    = 0xF02;
    constexpr std::uint16_t VERB_SET_FORMAT       = 0x200;
    constexpr std::uint16_t VERB_SET_AMP          = 0x300;
    constexpr std::uint16_t VERB_SET_CONNECT_SEL  = 0x701;
    constexpr std::uint16_t VERB_SET_POWER        = 0x705;
    constexpr std::uint16_t VERB_SET_STREAM_ID    = 0x706;
    constexpr std::uint16_t VERB_SET_PIN_CTL      = 0x707;
    constexpr std::uint16_t VERB_SET_EAPD         = 0x70C;

    constexpr std::uint16_t PARAM_NODE_COUNT   = 0x04;
    constexpr std::uint16_t PARAM_FUNCTION     = 0x05;
    constexpr std::uint16_t PARAM_WIDGET_CAP   = 0x09;
    constexpr std::uint16_t PARAM_PIN_CAP      = 0x0C;
    constexpr std::uint16_t PARAM_CONN_LEN     = 0x0E;
    constexpr std::uint16_t PARAM_AMP_OUT_CAP  = 0x12;

    constexpr std::uint16_t PINCAP_OUT = 1u << 4;
    constexpr std::uint16_t PIN_OUT_EN = 1u << 6;
    constexpr std::uint16_t PIN_HP_EN  = 1u << 7;
    constexpr std::uint32_t AMP_MUTE   = 1u << 7;
    constexpr std::uint32_t AMP_OUT_LR = (1u << 15) | (1u << 13) | (1u << 12);

    constexpr std::uint8_t AC_NODE_ROOT = 0;

    struct BdlEntry {
        std::uint64_t address;
        std::uint32_t length;
        std::uint32_t flags;
    };
    static_assert(sizeof(BdlEntry) == 16, "Une entree BDL HDA fait seize octets");

    struct Widget {
        std::uint8_t  nid = 0;
        std::uint8_t  type = 0;
        std::uint32_t caps = 0;
    };

    struct Hda {
        memory::MmioRegion mmio{};
        memory::DmaBuffer  corb{};
        memory::DmaBuffer  rirb{};
        memory::DmaBuffer  bdl{};
        memory::DmaBuffer  pcm{};
        Info               info{};
        std::uint32_t      corb_wp = 0;
        std::uint32_t      rirb_wp = 0;
        std::uint8_t       codec = 0;
        std::uint8_t       dac = 0;
        std::uint8_t       pin = 0;
        std::uint8_t       stream_index = 4;
        std::uint8_t       stream_tag = 1;
        std::uint32_t      amp_max = 0x7F;
        bool               has_amp = false;
        bool               ready = false;

        [[nodiscard]] std::uint32_t Read32(std::uint32_t offset) const {
            return mmio.At<std::uint32_t>(offset).Read();
        }
        [[nodiscard]] std::uint16_t Read16(std::uint32_t offset) const {
            return mmio.At<std::uint16_t>(offset).Read();
        }
        [[nodiscard]] std::uint8_t Read8(std::uint32_t offset) const {
            return mmio.At<std::uint8_t>(offset).Read();
        }
        void Write32(std::uint32_t offset, std::uint32_t value) {
            mmio.At<std::uint32_t>(offset).Write(value);
        }
        void Write16(std::uint32_t offset, std::uint16_t value) {
            mmio.At<std::uint16_t>(offset).Write(value);
        }
        void Write8(std::uint32_t offset, std::uint8_t value) {
            mmio.At<std::uint8_t>(offset).Write(value);
        }

        [[nodiscard]] bool Wait(std::uint32_t offset, std::uint32_t mask,
                                std::uint32_t expected, std::uint32_t spins) const {
            for (std::uint32_t index = 0; index < spins; ++index) {
                if ((Read32(offset) & mask) == expected) {
                    return true;
                }
                HAL::CPU::Relax();
            }
            return false;
        }

        [[nodiscard]] bool SendVerb(std::uint8_t cad, std::uint8_t nid,
                                    std::uint16_t verb, std::uint16_t payload,
                                    std::uint32_t& response) {
            // Une entrée de CORB : CAD[31:28] NID[27:20] VERB[19:8] PAYLOAD[7:0]
            // pour les verbes 12 bits, PAYLOAD[15:0] pour les verbes 4 bits.
            const std::uint32_t command =
                (static_cast<std::uint32_t>(cad) << 28) |
                (static_cast<std::uint32_t>(nid) << 20) |
                (static_cast<std::uint32_t>(verb) << 8) |
                static_cast<std::uint32_t>(payload);

            for (std::uint32_t spin = 0; spin < 200000; ++spin) {
                const std::uint32_t read = Read16(REG_CORBRP) & 0xFFu;
                if (((corb_wp + 1u) & 0xFFu) != read) {
                    break;
                }
                HAL::CPU::Relax();
            }

            auto* entries = static_cast<std::uint32_t*>(corb.Data());
            const std::uint32_t next = (corb_wp + 1u) & 0xFFu;
            entries[next] = command;
            corb.PrepareForDevice();
            Write16(REG_CORBWP, static_cast<std::uint16_t>(next));
            corb_wp = next;

            const std::uint32_t previous = rirb_wp;
            for (std::uint32_t spin = 0; spin < 500000; ++spin) {
                const std::uint32_t current = Read16(REG_RIRBWP) & 0xFFu;
                if (current != previous) {
                    rirb_wp = current;
                    rirb.CompleteFromDevice();
                    const auto* answers = static_cast<const std::uint32_t*>(rirb.Data());
                    response = answers[current * 2u];
                    return true;
                }
                HAL::CPU::Relax();
            }
            return false;
        }

        [[nodiscard]] std::uint32_t Param(std::uint8_t nid, std::uint16_t param) {
            std::uint32_t response = 0;
            (void)SendVerb(codec, nid, VERB_GET_PARAM, param, response);
            return response;
        }

        [[nodiscard]] std::uint32_t ConnectionCount(std::uint8_t nid) {
            return Param(nid, PARAM_CONN_LEN) & 0x7Fu;
        }

        [[nodiscard]] bool ConnectionAt(std::uint8_t nid, std::uint32_t index,
                                        std::uint8_t& value) {
            std::uint32_t response = 0;
            if (!SendVerb(codec, nid, VERB_GET_CONN_LIST,
                          static_cast<std::uint16_t>(index), response)) {
                return false;
            }
            // Quatre entrées de huit bits par réponse.
            const std::uint32_t slot = index & 3u;
            value = static_cast<std::uint8_t>((response >> (slot * 8u)) & 0xFFu);
            return value != 0;
        }

        [[nodiscard]] bool Reachable(std::uint8_t node, std::uint8_t target,
                                     std::uint32_t depth) {
            if (node == target) return true;
            if (depth == 0) return false;
            const std::uint32_t count = ConnectionCount(node);
            for (std::uint32_t index = 0; index < count && index < 32; ++index) {
                std::uint8_t child = 0;
                if (!ConnectionAt(node, index, child)) continue;
                if (Reachable(child, target, depth - 1)) return true;
            }
            return false;
        }

        bool SelectPath(std::uint8_t node, std::uint8_t target, std::uint32_t depth) {
            if (node == target) return true;
            if (depth == 0) return false;
            const std::uint32_t count = ConnectionCount(node);
            for (std::uint32_t index = 0; index < count && index < 32; ++index) {
                std::uint8_t child = 0;
                if (!ConnectionAt(node, index, child)) continue;
                if (!Reachable(child, target, depth - 1)) continue;
                std::uint32_t ignored = 0;
                (void)SendVerb(codec, node, VERB_SET_CONNECT_SEL,
                               static_cast<std::uint16_t>(index), ignored);
                return SelectPath(child, target, depth - 1);
            }
            return false;
        }

        void EnumerateFunction(std::uint8_t function) {
            Widget widgets[64]{};
            std::size_t count = 0;
            const std::uint32_t nodes = Param(function, PARAM_NODE_COUNT);
            const std::uint32_t first = nodes & 0xFFu;
            const std::uint32_t total = (nodes >> 16) & 0xFFu;
            for (std::uint32_t index = 0;
                 index < total && count < sizeof(widgets) / sizeof(widgets[0]);
                 ++index) {
                const std::uint8_t nid = static_cast<std::uint8_t>(first + index);
                const std::uint32_t caps = Param(nid, PARAM_WIDGET_CAP);
                if (caps == 0) continue;
                widgets[count].nid = nid;
                widgets[count].type = static_cast<std::uint8_t>((caps >> 20) & 0xFu);
                widgets[count].caps = caps;
                ++count;
            }

            for (std::size_t index = 0; index < count; ++index) {
                if (widgets[index].type != 0) continue; // DAC
                for (std::size_t pin_index = 0; pin_index < count; ++pin_index) {
                    if (widgets[pin_index].type != 4) continue; // Pin complex
                    const std::uint32_t caps = Param(widgets[pin_index].nid,
                                                     PARAM_PIN_CAP);
                    if ((caps & PINCAP_OUT) == 0) continue;
                    if (!Reachable(widgets[pin_index].nid, widgets[index].nid, 5)) {
                        continue;
                    }
                    dac = widgets[index].nid;
                    pin = widgets[pin_index].nid;
                    (void)SelectPath(pin, dac, 5);
                    return;
                }
            }

            // Repli : certains codecs exposent le DAC et la sortie sans liste
            // de connexions exploitable. On prend le premier de chaque.
            for (std::size_t index = 0; index < count; ++index) {
                if (widgets[index].type == 0 && dac == 0) dac = widgets[index].nid;
                if (widgets[index].type == 4 && pin == 0) {
                    const std::uint32_t caps = Param(widgets[index].nid, PARAM_PIN_CAP);
                    if ((caps & PINCAP_OUT) != 0) pin = widgets[index].nid;
                }
            }
        }

        bool ConfigureCodec() {
            const std::uint32_t states = Read16(REG_STATESTS);
            if (states == 0) {
                return false;
            }
            for (std::uint8_t cad = 0; cad < 15; ++cad) {
                if ((states & (1u << cad)) == 0) continue;
                codec = cad;
                const std::uint32_t functions = Param(AC_NODE_ROOT, PARAM_NODE_COUNT);
                const std::uint32_t first = functions & 0xFFu;
                const std::uint32_t total = (functions >> 16) & 0xFFu;
                for (std::uint32_t index = 0; index < total && dac == 0; ++index) {
                    const std::uint8_t nid = static_cast<std::uint8_t>(first + index);
                    if (Param(nid, PARAM_FUNCTION) == 1) {
                        EnumerateFunction(nid);
                    }
                }
                if (dac != 0 && pin != 0) break;
            }
            if (dac == 0 || pin == 0) {
                return false;
            }

            // Format 48 kHz, 16 bits, deux canaux (§3.7.1).
            constexpr std::uint16_t FORMAT_PCM_48K_16_2 = 0x0711;
            std::uint32_t ignored = 0;
            (void)SendVerb(codec, dac, VERB_SET_POWER, 0, ignored);
            (void)SendVerb(codec, dac, VERB_SET_FORMAT, FORMAT_PCM_48K_16_2, ignored);
            (void)SendVerb(codec, dac, VERB_SET_STREAM_ID,
                           static_cast<std::uint16_t>(stream_tag << 4), ignored);

            const std::uint32_t amp_caps = Param(dac, PARAM_AMP_OUT_CAP);
            has_amp = (amp_caps & 0x7F) != 0 || (amp_caps & 0x80000000u) != 0;
            if ((amp_caps & 0x7Fu) != 0) {
                amp_max = amp_caps & 0x7Fu;
            }
            (void)SendVerb(codec, pin, VERB_SET_POWER, 0, ignored);
            (void)SendVerb(codec, pin, VERB_SET_PIN_CTL,
                           static_cast<std::uint16_t>(PIN_OUT_EN | PIN_HP_EN), ignored);
            (void)SendVerb(codec, pin, VERB_SET_EAPD, 2, ignored);
            (void)SetVolume(100);
            return true;
        }

        bool SetVolume(std::uint32_t percent) {
            if (!has_amp) return false;
            if (percent > 100) percent = 100;
            const std::uint32_t gain = (percent * amp_max + 50u) / 100u;
            const std::uint32_t payload = AMP_OUT_LR |
                (percent == 0 ? AMP_MUTE : gain);
            std::uint32_t ignored = 0;
            (void)SendVerb(codec, dac, VERB_SET_AMP,
                           static_cast<std::uint16_t>(payload), ignored);
            info.volume = percent;
            return true;
        }

        bool StreamCommand(std::uint32_t offset, std::uint32_t value) {
            const std::uint32_t base = SD_BASE + stream_index * SD_STRIDE;
            Write32(base + offset, value);
            return true;
        }

        bool Play(const std::int16_t* samples, std::uint32_t frames) {
            if (!ready || samples == nullptr || frames == 0) return false;
            memcpy(pcm.Data(), samples, static_cast<std::size_t>(frames) * 4u);
            pcm.PrepareForDevice();

            auto* entries = static_cast<BdlEntry*>(bdl.Data());
            const std::uint32_t total_bytes = frames * 4u;
            std::uint32_t offset = 0;
            std::size_t count = 0;
            while (offset < total_bytes && count < MAX_BDL) {
                const std::uint32_t chunk =
                    (total_bytes - offset) > 65536u ? 65536u : (total_bytes - offset);
                const std::uint64_t address =
                    pcm.Physical().Value() + static_cast<std::uint64_t>(offset);
                entries[count].address = address;
                entries[count].length = chunk;
                entries[count].flags = 0;
                offset += chunk;
                ++count;
            }
            if (count == 0) return false;
            entries[count - 1].flags = 1; // IOC sur le dernier bloc.
            bdl.PrepareForDevice();

            const std::uint32_t base = SD_BASE + stream_index * SD_STRIDE;
            Write32(base + SD_CTL, 0);
            for (std::uint32_t spin = 0; spin < 100000; ++spin) {
                if ((Read32(base + SD_CTL) & 0x02u) == 0) break;
                HAL::CPU::Relax();
            }
            Write32(base + SD_CTL, 1); // SRST
            for (std::uint32_t spin = 0; spin < 100000; ++spin) {
                if ((Read32(base + SD_CTL) & 1u) != 0) break;
                HAL::CPU::Relax();
            }
            Write32(base + SD_CTL, 0);
            Write32(base + SD_CBL, total_bytes);
            Write16(base + SD_LVI, static_cast<std::uint16_t>(count - 1));
            Write16(base + SD_FMT, 0x0711);
            Write32(base + SD_BDLPL,
                    static_cast<std::uint32_t>(bdl.Physical().Value()));
            Write32(base + SD_BDLPU,
                    static_cast<std::uint32_t>(bdl.Physical().Value() >> 32));
            Write32(base + SD_CTL,
                    0x02u | (1u << 2) | (static_cast<std::uint32_t>(stream_tag) << 20));

            bool completed = false;
            const std::uint64_t limit = 500'000ull + static_cast<std::uint64_t>(frames) * 40ull;
            for (std::uint64_t spin = 0; spin < limit; ++spin) {
                if ((Read32(base + SD_CTL) & (1u << 26)) != 0) {
                    completed = true;
                    break;
                }
                HAL::CPU::Relax();
            }
            Write32(base + SD_CTL, 0);
            Write8(base + SD_STS, 0x1C);
            return completed;
        }

        void Stop() {
            if (!ready) return;
            const std::uint32_t base = SD_BASE + stream_index * SD_STRIDE;
            Write32(base + SD_CTL, 0);
        }

        bool Probe() {
            const auto bus = pci::Pci();
            if (bus.IsNone()) return false;
            const pci::PciDevice* device = nullptr;
            for (std::size_t index = 0; index < bus.Value()->DeviceCount(); ++index) {
                const pci::PciDevice& candidate = bus.Value()->DeviceAt(index);
                if (candidate.class_code == 0x04 && candidate.subclass == 0x03) {
                    device = &candidate;
                    break;
                }
            }
            if (device == nullptr) return false;
            const pci::PciBar& bar = device->bars[0];
            if (!bar.IsMemory() || bar.base == 0 || bar.size < 0x100) {
                return false;
            }
            if (bus.Value()->EnableBusMaster(*device).IsError()) {
                return false;
            }
            auto mapped = memory::MapDevice(bar.Physical(), bar.size, "hda-mmio");
            if (mapped.IsError()) return false;
            mmio = std::move(mapped.Value());
            if (mmio.Bytes() < 0x1000) return false;

            // Reset du contrôleur. Le codec est ensuite declare par STATESTS.
            Write32(REG_GCTL, 0);
            for (std::uint32_t spin = 0; spin < 500000; ++spin) {
                if ((Read32(REG_GCTL) & 1u) == 0) break;
                HAL::CPU::Relax();
            }
            Write32(REG_GCTL, 1);
            for (std::uint32_t spin = 0; spin < 500000; ++spin) {
                if ((Read32(REG_GCTL) & 1u) != 0) break;
                HAL::CPU::Relax();
            }
            for (std::uint32_t spin = 0; spin < 2000000; ++spin) {
                if (Read16(REG_STATESTS) != 0) break;
                HAL::CPU::Relax();
            }

            auto corb_buffer = memory::Dma().Allocate(256 * 4u,
                                                      memory::DmaConstraints::Bits32());
            auto rirb_buffer = memory::Dma().Allocate(256 * 8u,
                                                      memory::DmaConstraints::Bits32());
            auto bdl_buffer = memory::Dma().Allocate(MAX_BDL * sizeof(BdlEntry),
                                                     memory::DmaConstraints::Bits32());
            auto pcm_buffer = memory::Dma().Allocate(PCM_BYTES,
                                                     memory::DmaConstraints::Bits32());
            if (corb_buffer.IsError() || rirb_buffer.IsError() ||
                bdl_buffer.IsError() || pcm_buffer.IsError()) {
                return false;
            }
            corb = std::move(corb_buffer.Value());
            rirb = std::move(rirb_buffer.Value());
            bdl  = std::move(bdl_buffer.Value());
            pcm  = std::move(pcm_buffer.Value());
            memset(corb.Data(), 0, corb.Bytes());
            memset(rirb.Data(), 0, rirb.Bytes());

            Write8(REG_CORBSIZE, 0x02);
            Write8(REG_RIRBSIZE, 0x02);
            Write32(REG_CORBLBASE,
                    static_cast<std::uint32_t>(corb.Physical().Value()));
            Write32(REG_CORBUBASE,
                    static_cast<std::uint32_t>(corb.Physical().Value() >> 32));
            Write32(REG_RIRBLBASE,
                    static_cast<std::uint32_t>(rirb.Physical().Value()));
            Write32(REG_RIRBUBASE,
                    static_cast<std::uint32_t>(rirb.Physical().Value() >> 32));
            Write16(REG_CORBWP, 0);
            Write16(REG_CORBRP, 0x8000);
            for (std::uint32_t spin = 0; spin < 200000; ++spin) {
                if ((Read16(REG_CORBRP) & 0x8000u) == 0) break;
                HAL::CPU::Relax();
            }
            Write16(REG_CORBRP, 0);
            Write16(REG_RIRBWP, 0x8000);
            Write16(REG_RINTCNT, 0xFF);
            Write8(REG_CORBCTL, 0x02);
            Write8(REG_RIRBCTL, 0x02);
            corb_wp = 0;
            rirb_wp = 0;

            const std::uint32_t gcap = Read16(REG_GCAP);
            const std::uint32_t input_streams = (gcap >> 8) & 0x0Fu;
            const std::uint32_t output_streams = (gcap >> 12) & 0x0Fu;
            if (output_streams == 0) return false;
            stream_index = static_cast<std::uint8_t>(input_streams);
            if (stream_index > 7) stream_index = 4;
            stream_tag = 1;

            if (!ConfigureCodec()) return false;

            ready = true;
            info.sample_rate = SAMPLE_RATE;
            info.channels = 2;
            info.bits = 16;
            info.capacity_frames = PCM_BYTES / 4u;
            info.period_frames = 2048;
            info.volume = 100;
            const char label[] = "Intel HDA";
            for (std::size_t index = 0;
                 index < sizeof(info.name) - 1 && index < sizeof(label); ++index) {
                info.name[index] = label[index];
            }
            return true;
        }
    };

    BackendOps g_ops{
        [](void* context, const std::int16_t* pcm, std::uint32_t frames) {
            return static_cast<Hda*>(context)->Play(pcm, frames);
        },
        [](void* context) { static_cast<Hda*>(context)->Stop(); },
        [](void* context, std::uint32_t percent) {
            return static_cast<Hda*>(context)->SetVolume(percent);
        },
    };

} /* namespace */

bool ProbeHda() {
    alignas(Hda) static std::uint8_t storage[sizeof(Hda)]{};
    static Hda* device = nullptr;
    if (device == nullptr) {
        device = new (static_cast<void*>(storage)) Hda();
    }
    if (device->ready) return true;
    if (!device->Probe()) return false;
    Backend backend{};
    backend.name = "Intel HDA";
    backend.ops = &g_ops;
    backend.context = device;
    backend.info = device->info;
    backend.priority = 30;
    return Register(backend);
}

#else

bool ProbeHda() {
    return false;
}

#endif

} // namespace aura::kernel::audio::detail
