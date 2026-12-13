#pragma once

/**
 * @file format.hpp
 * @brief Formats d'échantillons et conversions, inspirés de `SDL_AudioSpec`.
 *
 * Le moteur interne travaille en S16 entrelacé, mais l'API accepte les
 * formats que SDL3 expose couramment (U8, S8, S16, S32, F32) et les conversions
 * de canaux mono, stéréo, quadri, 5.1 et 7.1. F32 est décodé et encodé par
 * manipulation de bits : aucun calcul flottant n'est nécessaire.
 */

#include <cstddef>
#include <cstdint>

namespace aura::audio {

    enum class SampleFormat : std::uint8_t {
        Unknown = 0,
        U8,
        S8,
        S16,
        S32,
        F32,
    };

    struct AudioSpec {
        SampleFormat format = SampleFormat::S16;
        std::uint32_t sample_rate = 48'000;
        std::uint8_t  channels = 2;

        [[nodiscard]] bool operator==(const AudioSpec&) const = default;
    };

    [[nodiscard]] bool IsValid(const AudioSpec& spec);
    [[nodiscard]] std::uint32_t BytesPerSample(SampleFormat format);
    [[nodiscard]] std::uint32_t BytesPerFrame(const AudioSpec& spec);
    [[nodiscard]] std::uint64_t FramesToBytes(const AudioSpec& spec, std::uint32_t frames);
    [[nodiscard]] std::uint32_t MsToFrames(const AudioSpec& spec, std::uint32_t milliseconds);
    [[nodiscard]] std::uint32_t FramesToMs(const AudioSpec& spec, std::uint32_t frames);

    /// Décode un échantillon en Q15 (S16).
    [[nodiscard]] std::int32_t DecodeSample(const void* data, SampleFormat format,
                                            std::uint64_t index);
    /// Encode un échantillon Q15 dans le format demandé.
    void EncodeSample(void* data, SampleFormat format, std::uint64_t index,
                      std::int32_t value);

    /// Convertit un tampon complet (format et canaux).
    void Convert(const void* source, const AudioSpec& source_spec,
                 void* destination, const AudioSpec& destination_spec,
                 std::uint32_t frames);

    /// Conversion de canaux entre des échantillons S16 déjà décodés.
    void ConvertChannels(const std::int16_t* source, std::uint8_t source_channels,
                         std::int16_t* destination, std::uint8_t destination_channels,
                         std::uint32_t frames);

    /// Convertit un tampon S16 vers un autre format, sans changer les canaux.
    void ConvertFormat(const void* source, SampleFormat source_format,
                       void* destination, SampleFormat destination_format,
                       std::uint8_t channels, std::uint32_t frames);

} // namespace aura::audio
