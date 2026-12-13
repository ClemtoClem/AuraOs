#include "audio/backend.hpp"

#include <new>
#include <utility>

#include "hal/cpu.hpp"
#include "kernel/memory.hpp"
#include "memory/dma/dma_allocator.hpp"

#if defined(ARCH_X86_64)
#include "dev/pci/pci.hpp"
#include "hal/io.hpp"
#endif

namespace aura::kernel::audio::detail {

#if defined(ARCH_X86_64)

namespace {

    constexpr std::uint32_t SAMPLE_RATE = 48'000;
    constexpr std::uint32_t MAX_FRAMES_PER_BLOCK = 0x7FFFu;
    constexpr std::size_t   BDL_ENTRIES = 32;
    constexpr std::size_t   PCM_BYTES = 256u * 1024u;

    constexpr std::uint16_t NAM_RESET      = 0x00;
    constexpr std::uint16_t NAM_MASTER_VOL = 0x02;
    constexpr std::uint16_t NAM_PCM_VOL    = 0x18;
    constexpr std::uint16_t NAM_EXT_AUDIO  = 0x2A;
    constexpr std::uint16_t NAM_PCM_RATE   = 0x2C;

    constexpr std::uint16_t PO_BDBAR = 0x10;
    constexpr std::uint16_t PO_LVI   = 0x15;
    constexpr std::uint16_t PO_SR    = 0x16;
    constexpr std::uint16_t PO_CR    = 0x1B;
    constexpr std::uint16_t GLOB_CNT = 0x2C;
    constexpr std::uint16_t GLOB_STA = 0x30;

    struct BdlEntry {
        std::uint32_t address;
        std::uint16_t samples;
        std::uint16_t flags;
    };
    static_assert(sizeof(BdlEntry) == 8, "Une entree BDL AC'97 fait huit octets");

    struct Ac97 {
        Info              info{};
        memory::DmaBuffer pcm{};
        memory::DmaBuffer bdl{};
        std::uint32_t     nam  = 0;
        std::uint32_t     nabm = 0;
        bool              ready = false;

        void Out8(std::uint16_t port, std::uint8_t value) {
            HAL::IO::PortOut8(port, value);
        }
        void Out16(std::uint16_t port, std::uint16_t value) {
            HAL::IO::PortOut16(port, value);
        }
        void Out32(std::uint16_t port, std::uint32_t value) {
            HAL::IO::PortOut32(port, value);
        }
        std::uint8_t In8(std::uint16_t port) {
            return HAL::IO::PortIn8(port);
        }
        std::uint16_t In16(std::uint16_t port) {
            return HAL::IO::PortIn16(port);
        }
        std::uint32_t In32(std::uint16_t port) {
            return HAL::IO::PortIn32(port);
        }

        void NamWrite(std::uint16_t reg, std::uint16_t value) {
            Out16(static_cast<std::uint16_t>(nam + reg), value);
        }

        void ConfigureCodec() {
            NamWrite(NAM_RESET, 0xFFFF);
            for (std::uint32_t spin = 0; spin < 100000; ++spin) {
                HAL::CPU::Relax();
            }
            NamWrite(NAM_MASTER_VOL, 0x0000);
            NamWrite(NAM_PCM_VOL, 0x0000);
            // VRA : le codec accepte une frequence programmable.
            NamWrite(NAM_EXT_AUDIO, 0x0001);
            NamWrite(NAM_PCM_RATE, static_cast<std::uint16_t>(SAMPLE_RATE));

            Out32(static_cast<std::uint16_t>(nabm + GLOB_CNT), 0x00000002);
            for (std::uint32_t spin = 0; spin < 100000; ++spin) {
                if ((In32(static_cast<std::uint16_t>(nabm + GLOB_STA)) &
                     0x100u) != 0) {
                    break;
                }
                HAL::CPU::Relax();
            }
        }

        bool SetVolume(std::uint32_t percent) {
            if (!ready) return false;
            if (percent > 100) percent = 100;
            const std::uint32_t attenuation = ((100u - percent) * 0x1Fu) / 100u;
            const std::uint16_t value = static_cast<std::uint16_t>(
                (attenuation << 8) | (percent == 0 ? 0x8000u : 0u));
            NamWrite(NAM_MASTER_VOL, value);
            NamWrite(NAM_PCM_VOL, value);
            info.volume = percent;
            return true;
        }

        bool Play(const std::int16_t* pcm_data, std::uint32_t frames) {
            if (!ready || pcm_data == nullptr || frames == 0) {
                return false;
            }
            memcpy(pcm.Data(), pcm_data, static_cast<std::size_t>(frames) * 4u);
            pcm.PrepareForDevice();

            auto* entries = static_cast<BdlEntry*>(bdl.Data());
            std::uint32_t offset = 0;
            std::size_t   count  = 0;
            while (offset < frames && count < BDL_ENTRIES) {
                const std::uint32_t chunk =
                    (frames - offset) < MAX_FRAMES_PER_BLOCK ? (frames - offset)
                                                             : MAX_FRAMES_PER_BLOCK;
                const std::uint64_t address =
                    pcm.Physical().Value() + static_cast<std::uint64_t>(offset) * 4u;
                if (address > 0xFFFF'FFFFull) {
                    return false;
                }
                entries[count].address = static_cast<std::uint32_t>(address);
                entries[count].samples = static_cast<std::uint16_t>(chunk * 2u);
                entries[count].flags   = 0;
                offset += chunk;
                ++count;
            }
            if (count == 0) {
                return false;
            }
            entries[count - 1].flags = 0x4000; // IOC sur le dernier bloc.
            bdl.PrepareForDevice();

            Out8(static_cast<std::uint16_t>(nabm + PO_CR), 0x02);
            for (std::uint32_t spin = 0; spin < 100000; ++spin) {
                if ((In8(static_cast<std::uint16_t>(nabm + PO_CR)) & 0x02u) == 0) {
                    break;
                }
                HAL::CPU::Relax();
            }
            Out32(static_cast<std::uint16_t>(nabm + PO_BDBAR),
                  static_cast<std::uint32_t>(bdl.Physical().Value()));
            Out8(static_cast<std::uint16_t>(nabm + PO_LVI),
                 static_cast<std::uint8_t>(count - 1));
            Out16(static_cast<std::uint16_t>(nabm + PO_SR), 0x001C);
            Out8(static_cast<std::uint16_t>(nabm + PO_CR), 0x01);

            // Attente de fin de bloc. Le contrôleur met DCH a un quand la liste
            // est terminee ; le délai borne evite de bloquer un noyau sur un
            // codec muet.
            for (std::uint64_t spin = 0; spin < 200'000'000ull; ++spin) {
                if ((In16(static_cast<std::uint16_t>(nabm + PO_SR)) & 0x0001u) != 0) {
                    Out8(static_cast<std::uint16_t>(nabm + PO_CR), 0);
                    return true;
                }
                HAL::CPU::Relax();
            }
            Out8(static_cast<std::uint16_t>(nabm + PO_CR), 0);
            return false;
        }

        void Stop() {
            if (ready) {
                Out8(static_cast<std::uint16_t>(nabm + PO_CR), 0);
            }
        }

        bool Probe() {
            const auto bus = pci::Pci();
            if (bus.IsNone()) {
                return false;
            }

            const pci::PciDevice* device = nullptr;
            for (std::size_t index = 0; index < bus.Value()->DeviceCount(); ++index) {
                const pci::PciDevice& candidate = bus.Value()->DeviceAt(index);
                if ((candidate.class_code == 0x04 && candidate.subclass == 0x01) ||
                    (candidate.vendor == 0x8086 && candidate.device == 0x2415)) {
                    device = &candidate;
                    break;
                }
            }
            if (device == nullptr) {
                return false;
            }

            const pci::PciBar& nam_bar  = device->bars[0];
            const pci::PciBar& nabm_bar = device->bars[1];
            if (nam_bar.kind != pci::BarKind::PortIo ||
                nabm_bar.kind != pci::BarKind::PortIo ||
                nam_bar.base == 0 || nabm_bar.base == 0) {
                return false;
            }

            if (bus.Value()->EnableBusMaster(*device).IsError()) {
                return false;
            }

            nam  = static_cast<std::uint32_t>(nam_bar.base);
            nabm = static_cast<std::uint32_t>(nabm_bar.base);

            auto pcm_buffer = memory::Dma().Allocate(PCM_BYTES,
                                                     memory::DmaConstraints::Bits32());
            if (pcm_buffer.IsError()) {
                return false;
            }
            pcm = std::move(pcm_buffer.Value());

            auto bdl_buffer = memory::Dma().Allocate(BDL_ENTRIES * sizeof(BdlEntry),
                                                     memory::DmaConstraints::Bits32());
            if (bdl_buffer.IsError()) {
                return false;
            }
            bdl = std::move(bdl_buffer.Value());

            ready = true;
            info.sample_rate = SAMPLE_RATE;
            info.channels    = 2;
            info.bits        = 16;
            info.capacity_frames = static_cast<std::uint32_t>(PCM_BYTES / 4u);
            info.period_frames = 2048;
            info.volume = 100;
            const char label[] = "AC'97";
            for (std::size_t index = 0;
                 index < sizeof(info.name) - 1 && index < sizeof(label); ++index) {
                info.name[index] = label[index];
            }

            ConfigureCodec();
            (void)SetVolume(100);
            return true;
        }
    };

    BackendOps g_ops{
        [](void* context, const std::int16_t* pcm, std::uint32_t frames) {
            return static_cast<Ac97*>(context)->Play(pcm, frames);
        },
        [](void* context) { static_cast<Ac97*>(context)->Stop(); },
        [](void* context, std::uint32_t percent) {
            return static_cast<Ac97*>(context)->SetVolume(percent);
        },
    };

} /* namespace */

bool ProbeAc97() {
    alignas(Ac97) static std::uint8_t storage[sizeof(Ac97)]{};
    static Ac97* device = nullptr;
    if (device == nullptr) {
        device = new (static_cast<void*>(storage)) Ac97();
    }
    if (device->ready) {
        return true;
    }
    if (!device->Probe()) {
        return false;
    }
    Backend backend{};
    backend.name = "AC'97";
    backend.ops = &g_ops;
    backend.context = device;
    backend.info = device->info;
    backend.priority = 10;
    return Register(backend);
}

#else

bool ProbeAc97() {
    return false;
}

#endif

} // namespace aura::kernel::audio::detail
