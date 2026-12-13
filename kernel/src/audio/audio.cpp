#include "audio/audio.hpp"

#include <new>
#include <utility>

#include "hal/cpu.hpp"
#include "kernel/memory.hpp"
#include "memory/dma/dma_allocator.hpp"

#if defined(ARCH_X86_64)
#include "dev/pci/pci.hpp"
#include "hal/io.hpp"
#endif

namespace aura::kernel::audio {

namespace {

    constexpr std::uint32_t SAMPLE_RATE = 48'000;
    constexpr std::uint32_t MAX_FRAMES_PER_BLOCK = 0x7FFFu;
    constexpr std::size_t   BDL_ENTRIES = 32;
    constexpr std::size_t   PCM_BYTES = 256u * 1024u;

    struct State {
        Info          info{};
        bool          ready = false;
        memory::DmaBuffer pcm{};
        memory::DmaBuffer bdl{};
        std::uint32_t nam  = 0;
        std::uint32_t nabm = 0;
    };

    alignas(State) std::uint8_t g_storage[sizeof(State)]{};
    State* g_state = nullptr;

    State& StateRef() {
        return *g_state;
    }

#if defined(ARCH_X86_64)

    constexpr std::uint16_t NAM_RESET       = 0x00;
    constexpr std::uint16_t NAM_MASTER_VOL  = 0x02;
    constexpr std::uint16_t NAM_PCM_VOL     = 0x18;
    constexpr std::uint16_t NAM_EXT_AUDIO   = 0x28;
    constexpr std::uint16_t NAM_PCM_RATE    = 0x2C;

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
        Out16(static_cast<std::uint16_t>(StateRef().nam + reg), value);
    }

    void ConfigureCodec() {
        // Cold reset du codec, puis volume PCM au maximum.
        NamWrite(NAM_RESET, 0xFFFF);
        for (std::uint32_t spin = 0; spin < 100000; ++spin) {
            HAL::CPU::Relax();
        }
        NamWrite(NAM_MASTER_VOL, 0x0000);
        NamWrite(NAM_PCM_VOL, 0x0000);
        // VRA : le codec accepte une frequence programmable.
        NamWrite(NAM_EXT_AUDIO, 0x0001);
        NamWrite(NAM_PCM_RATE, static_cast<std::uint16_t>(SAMPLE_RATE));

        Out32(static_cast<std::uint16_t>(StateRef().nabm + GLOB_CNT), 0x00000002);
        for (std::uint32_t spin = 0; spin < 100000; ++spin) {
            if ((In32(static_cast<std::uint16_t>(StateRef().nabm + GLOB_STA)) &
                 0x100u) != 0) {
                break;
            }
            HAL::CPU::Relax();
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

        const pci::PciBar& nam  = device->bars[0];
        const pci::PciBar& nabm = device->bars[1];
        if (nam.kind != pci::BarKind::PortIo || nabm.kind != pci::BarKind::PortIo ||
            nam.base == 0 || nabm.base == 0) {
            return false;
        }

        if (bus.Value()->EnableBusMaster(*device).IsError()) {
            return false;
        }

        State& state = StateRef();
        state.nam    = static_cast<std::uint32_t>(nam.base);
        state.nabm   = static_cast<std::uint32_t>(nabm.base);

        auto pcm = memory::Dma().Allocate(PCM_BYTES,
                                          memory::DmaConstraints::Bits32());
        if (pcm.IsError()) {
            return false;
        }
        state.pcm = std::move(pcm.Value());

        auto bdl = memory::Dma().Allocate(BDL_ENTRIES * sizeof(BdlEntry),
                                          memory::DmaConstraints::Bits32());
        if (bdl.IsError()) {
            return false;
        }
        state.bdl = std::move(bdl.Value());

        state.ready = true;
        state.info.sample_rate = SAMPLE_RATE;
        state.info.channels    = 2;
        state.info.bits        = 16;
        state.info.ready       = true;
        for (std::size_t index = 0; index < sizeof(state.info.name) - 1 &&
                                    index < 6; ++index) {
            state.info.name[index] = "AC'97"[index];
        }
        state.info.name[6] = '\0';

        ConfigureCodec();
        return true;
    }

#endif /* ARCH_X86_64 */

} /* namespace */

bool Initialise() {
    if (g_state != nullptr) {
        return g_state->ready;
    }

    g_state = new (static_cast<void*>(g_storage)) State();

#if defined(ARCH_X86_64)
    if (!Probe()) {
        g_state->ready = false;
        return false;
    }
    return true;
#else
    return false;
#endif
}

const Info& DeviceInfo() {
    static const Info empty{};
    return g_state != nullptr ? g_state->info : empty;
}

bool IsReady() {
    return g_state != nullptr && g_state->ready;
}

std::uint32_t CapacityFrames() {
    if (!IsReady()) {
        return 0;
    }
    return static_cast<std::uint32_t>(g_state->pcm.Bytes() / 4u);
}

#if defined(ARCH_X86_64)

bool Play(const std::int16_t* pcm, std::uint32_t frames) {
    if (!IsReady() || pcm == nullptr || frames == 0 ||
        frames > CapacityFrames()) {
        return false;
    }

    State& state = StateRef();
    memcpy(state.pcm.Data(), pcm, static_cast<std::size_t>(frames) * 4u);
    state.pcm.PrepareForDevice();

    auto* bdl = static_cast<BdlEntry*>(state.bdl.Data());
    std::uint32_t offset = 0;
    std::size_t   count  = 0;
    while (offset < frames && count < BDL_ENTRIES) {
        const std::uint32_t chunk =
            (frames - offset) < MAX_FRAMES_PER_BLOCK ? (frames - offset)
                                                     : MAX_FRAMES_PER_BLOCK;
        const std::uint64_t address = state.pcm.Physical().Value() + offset * 4u;
        if (address > 0xFFFF'FFFFull) {
            return false;
        }
        bdl[count].address = static_cast<std::uint32_t>(address);
        bdl[count].samples = static_cast<std::uint16_t>(chunk * 2u);
        bdl[count].flags   = 0;
        offset += chunk;
        ++count;
    }
    if (count == 0) {
        return false;
    }
    bdl[count - 1].flags = 0x4000; // IOC sur le dernier bloc.
    state.bdl.PrepareForDevice();

    Out8(static_cast<std::uint16_t>(state.nabm + PO_CR), 0x02);
    for (std::uint32_t spin = 0; spin < 100000; ++spin) {
        if ((In8(static_cast<std::uint16_t>(state.nabm + PO_CR)) & 0x02u) == 0) {
            break;
        }
        HAL::CPU::Relax();
    }
    Out32(static_cast<std::uint16_t>(state.nabm + PO_BDBAR),
          static_cast<std::uint32_t>(state.bdl.Physical().Value()));
    Out8(static_cast<std::uint16_t>(state.nabm + PO_LVI),
         static_cast<std::uint8_t>(count - 1));
    Out16(static_cast<std::uint16_t>(state.nabm + PO_SR), 0x001C);
    Out8(static_cast<std::uint16_t>(state.nabm + PO_CR), 0x01);

    // Attente de fin de bloc. Le contrôleur met DCH a un quand la liste est
    // terminee ; le délai borne evite de bloquer un noyau sur un codec muet.
    for (std::uint64_t spin = 0; spin < 200'000'000ull; ++spin) {
        if ((In16(static_cast<std::uint16_t>(state.nabm + PO_SR)) & 0x0001u) != 0) {
            Out8(static_cast<std::uint16_t>(state.nabm + PO_CR), 0);
            return true;
        }
        HAL::CPU::Relax();
    }
    Out8(static_cast<std::uint16_t>(state.nabm + PO_CR), 0);
    return false;
}

void Stop() {
    if (!IsReady()) {
        return;
    }
    Out8(static_cast<std::uint16_t>(StateRef().nabm + PO_CR), 0);
}

#else

bool Play(const std::int16_t*, std::uint32_t) {
    return false;
}

void Stop() {}

#endif

} /* namespace aura::kernel::audio */
