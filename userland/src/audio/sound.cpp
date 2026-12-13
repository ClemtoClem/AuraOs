#include "audio/sound.hpp"

#include <cstddef>

#include "audio/math.hpp"
#include "kernel/memory.hpp"
#include "sys/abi.hpp"

namespace aura::audio {

namespace {

    [[nodiscard]] std::uint16_t Read16(const std::uint8_t* data) {
        return static_cast<std::uint16_t>(data[0]) |
               static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[1]) << 8);
    }

    [[nodiscard]] std::uint32_t Read32(const std::uint8_t* data) {
        return static_cast<std::uint32_t>(data[0]) |
               (static_cast<std::uint32_t>(data[1]) << 8) |
               (static_cast<std::uint32_t>(data[2]) << 16) |
               (static_cast<std::uint32_t>(data[3]) << 24);
    }

    void SetError(aura::kernel::lib::Text* error, const char* message) {
        if (error != nullptr) error->Assign(message);
    }

    [[nodiscard]] std::int32_t DecodePcm(const std::uint8_t* frame, std::uint16_t bits,
                                         std::uint32_t channel) {
        const std::size_t bytes = bits / 8u;
        const std::uint8_t* sample = frame + channel * bytes;
        switch (bits) {
        case 8:
            return (static_cast<std::int32_t>(sample[0]) - 128) << 8;
        case 16:
            return static_cast<std::int16_t>(Read16(sample));
        case 24: {
            const std::int32_t value =
                static_cast<std::int32_t>(sample[0]) |
                (static_cast<std::int32_t>(sample[1]) << 8) |
                (static_cast<std::int32_t>(sample[2]) << 16);
            return (value & 0x80'0000) != 0 ? (value | ~0xFF'FFFF) >> 8 : value >> 8;
        }
        case 32:
            return static_cast<std::int32_t>(Read32(sample)) >> 16;
        default:
            return 0;
        }
    }

    struct WavFormat {
        std::uint16_t format = 0;
        std::uint16_t channels = 0;
        std::uint32_t rate = 0;
        std::uint16_t bits = 0;
        std::uint16_t block_align = 0;
        const std::uint8_t* data = nullptr;
        std::uint64_t bytes = 0;
        bool valid = false;
    };

    [[nodiscard]] WavFormat ParseFormat(const std::uint8_t* data, std::size_t size) {
        WavFormat wav{};
        if (data == nullptr || size < 12 ||
            data[0] != 'R' || data[1] != 'I' || data[2] != 'F' || data[3] != 'F' ||
            data[8] != 'W' || data[9] != 'A' || data[10] != 'V' || data[11] != 'E') {
            return wav;
        }
        std::size_t offset = 12;
        while (offset + 8 <= size) {
            const std::uint8_t* header = data + offset;
            const std::uint32_t chunk_size = Read32(header + 4);
            const std::size_t payload = offset + 8;
            if (chunk_size > size - payload) return wav;
            if (header[0] == 'f' && header[1] == 'm' && header[2] == 't' &&
                header[3] == ' ') {
                if (chunk_size < 16) return wav;
                wav.format = Read16(data + payload);
                wav.channels = Read16(data + payload + 2);
                wav.rate = Read32(data + payload + 4);
                wav.block_align = Read16(data + payload + 12);
                wav.bits = Read16(data + payload + 14);
                if (wav.format == 0xFFFE && chunk_size >= 40) {
                    wav.format = Read16(data + payload + 24);
                }
            } else if (header[0] == 'd' && header[1] == 'a' && header[2] == 't' &&
                       header[3] == 'a') {
                wav.data = data + payload;
                wav.bytes = chunk_size;
            }
            offset = payload + chunk_size;
            if ((offset & 1u) != 0) ++offset;
        }
        const std::uint16_t bytes = static_cast<std::uint16_t>(wav.bits / 8u);
        wav.valid = (wav.format == 1 || wav.format == 3) && wav.channels >= 1 &&
                    wav.channels <= 8 && wav.rate >= 4000 && wav.rate <= 384000 &&
                    (wav.bits == 8 || wav.bits == 16 || wav.bits == 24 ||
                     wav.bits == 32) &&
                    wav.block_align == wav.channels * bytes && wav.data != nullptr &&
                    wav.bytes >= wav.block_align;
        return wav;
    }

} /* namespace */

Sound::~Sound() {
    Release();
}

void Sound::Release() {
    free(m_samples);
    m_samples = nullptr;
    m_frames = 0;
}

Sound* Sound::Allocate(const AudioSpec& spec, std::uint32_t frames) {
    if (!IsValid(spec) || frames == 0) return nullptr;
    auto* sound = new Sound();
    if (sound == nullptr) return nullptr;
    const std::size_t samples = static_cast<std::size_t>(frames) * spec.channels;
    sound->m_samples = static_cast<std::int16_t*>(malloc(samples * sizeof(std::int16_t)));
    if (sound->m_samples == nullptr) {
        delete sound;
        return nullptr;
    }
    sound->m_spec = spec;
    sound->m_frames = frames;
    return sound;
}

bool Sound::ParseWav(const std::uint8_t* data, std::size_t size,
                     aura::kernel::lib::Text* error) {
    const WavFormat wav = ParseFormat(data, size);
    if (!wav.valid) {
        SetError(error, "WAV PCM non supporte");
        return false;
    }
    const std::uint32_t frames = static_cast<std::uint32_t>(wav.bytes / wav.block_align);
    const AudioSpec spec{SampleFormat::S16, wav.rate,
                         static_cast<std::uint8_t>(wav.channels)};
    Sound* sound = Allocate(spec, frames);
    if (sound == nullptr) {
        SetError(error, "memoire insuffisante pour le son");
        return false;
    }
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        const std::uint8_t* source = wav.data + static_cast<std::size_t>(frame) * wav.block_align;
        for (std::uint16_t channel = 0; channel < wav.channels; ++channel) {
            const std::int32_t value =
                wav.format == 3
                    ? DecodeSample(source, SampleFormat::F32, channel)
                    : DecodePcm(source, wav.bits, channel);
            sound->m_samples[static_cast<std::size_t>(frame) * wav.channels + channel] =
                static_cast<std::int16_t>(math::Saturate16(value));
        }
    }
    m_samples = sound->m_samples;
    m_spec = sound->m_spec;
    m_frames = sound->m_frames;
    sound->m_samples = nullptr;
    sound->m_frames = 0;
    delete sound;
    return true;
}

Sound* Sound::LoadWav(const std::uint8_t* data, std::size_t size,
                      aura::kernel::lib::Text* error) {
    auto* sound = new Sound();
    if (sound == nullptr) {
        SetError(error, "memoire insuffisante");
        return nullptr;
    }
    if (!sound->ParseWav(data, size, error)) {
        delete sound;
        return nullptr;
    }
    return sound;
}

Sound* Sound::LoadFile(aura::kernel::lib::StringView path,
                       aura::kernel::lib::Text* error) {
    using namespace aura::kernel;
    sys::FileStat stat{};
    const auto stated = sys::Invoke(
        sys::Number::FileStat,
        sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                      reinterpret_cast<std::uintptr_t>(&stat)));
    if (!stated.IsOk() || stat.kind != 0 || stat.size == 0 ||
        stat.size > 64u * 1024u * 1024u) {
        SetError(error, "fichier audio absent ou trop grand");
        return nullptr;
    }
    auto* data = static_cast<std::uint8_t*>(malloc(static_cast<std::size_t>(stat.size)));
    if (data == nullptr) {
        SetError(error, "memoire insuffisante");
        return nullptr;
    }
    std::uint64_t offset = 0;
    while (offset < stat.size) {
        const std::uint64_t remaining = stat.size - offset;
        const std::uint64_t chunk = remaining < sys::MAX_IO ? remaining : sys::MAX_IO;
        const auto read = sys::Invoke(
            sys::Number::FileRead,
            sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                          offset, reinterpret_cast<std::uintptr_t>(data + offset), chunk));
        if (!read.IsOk() || read.value <= 0) {
            free(data);
            SetError(error, "lecture audio interrompue");
            return nullptr;
        }
        offset += static_cast<std::uint64_t>(read.value);
    }
    Sound* sound = LoadWav(data, static_cast<std::size_t>(stat.size), error);
    free(data);
    return sound;
}

Sound* Sound::CreateSineWave(std::uint32_t hz, std::int32_t amplitude_q15,
                             std::uint32_t milliseconds, std::uint32_t sample_rate,
                             std::uint8_t channels) {
    if (sample_rate == 0 || milliseconds == 0 || hz == 0) return nullptr;
    const std::uint32_t frames = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(milliseconds) * sample_rate) / 1000);
    const AudioSpec spec{SampleFormat::S16, sample_rate, channels};
    Sound* sound = Allocate(spec, frames);
    if (sound == nullptr) return nullptr;
    math::Oscillator oscillator;
    oscillator.SetFrequency(hz, sample_rate);
    amplitude_q15 = math::Clamp(amplitude_q15, 0, math::Q15_MAX);
    const std::uint32_t fade = sample_rate / 200 + 1; // 5 ms
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        std::int32_t envelope = math::Q15_ONE;
        if (frame < fade) {
            envelope = static_cast<std::int32_t>(
                (static_cast<std::uint64_t>(math::Q15_ONE) * frame) / fade);
        } else if (frame + fade >= frames) {
            envelope = static_cast<std::int32_t>(
                (static_cast<std::uint64_t>(math::Q15_ONE) * (frames - 1 - frame)) / fade);
        }
        const std::int32_t value = math::MulQ15(oscillator.Next(math::Waveform::Sine),
                                                math::MulQ15(amplitude_q15, envelope));
        for (std::uint8_t channel = 0; channel < channels; ++channel) {
            sound->m_samples[static_cast<std::size_t>(frame) * channels + channel] =
                static_cast<std::int16_t>(value);
        }
    }
    return sound;
}

Sound* Sound::CreateSilence(std::uint32_t frames, std::uint32_t sample_rate,
                            std::uint8_t channels) {
    const AudioSpec spec{SampleFormat::S16, sample_rate, channels};
    Sound* sound = Allocate(spec, frames);
    if (sound != nullptr) {
        memset(sound->m_samples, 0,
               static_cast<std::size_t>(frames) * channels * sizeof(std::int16_t));
    }
    return sound;
}

std::uint32_t Sound::DurationMs() const {
    if (!Valid() || m_spec.sample_rate == 0) return 0;
    return static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(m_frames) * 1000) / m_spec.sample_rate);
}

} // namespace aura::audio
