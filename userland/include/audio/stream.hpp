#pragma once

/**
 * @file stream.hpp
 * @brief Flux de conversion à la manière de `SDL_AudioStream`.
 *
 * Un flux accepte des octets dans un format source, les convertit, les
 * rééchantillonne et les rend dans un format destination. Il conserve la
 * continuité entre les appels, ce qui permet d'alimenter un périphérique par
 * petits morceaux.
 */

#include <cstddef>
#include <cstdint>

#include "audio/format.hpp"
#include "audio/resampler.hpp"

namespace aura::audio {

    class AudioStream {
    public:
        AudioStream() = default;
        ~AudioStream();
        AudioStream(const AudioStream&) = delete;
        AudioStream& operator=(const AudioStream&) = delete;

        [[nodiscard]] bool Configure(const AudioSpec& source,
                                     const AudioSpec& destination,
                                     ResampleQuality quality = ResampleQuality::Linear);
        /// Ajoute des octets sources. Les octets incomplets sont ignorés.
        [[nodiscard]] bool Put(const void* data, std::size_t bytes);
        /// Retire au plus `frames` trames destination.
        [[nodiscard]] std::uint32_t Get(void* data, std::uint32_t frames);
        /// Termine le flux : les dernières trames sont complétées par du silence.
        void Flush();
        void Clear();

        [[nodiscard]] std::uint32_t Available() const { return m_output_frames; }
        [[nodiscard]] const AudioSpec& SourceSpec() const { return m_source; }
        [[nodiscard]] const AudioSpec& DestinationSpec() const { return m_destination; }

    private:
        [[nodiscard]] bool Reserve(std::uint32_t frames);
        [[nodiscard]] bool Append(const std::int16_t* samples, std::uint32_t frames);

        AudioSpec m_source{};
        AudioSpec m_destination{};
        Resampler m_resampler{};
        std::int16_t* m_input = nullptr;
        std::uint32_t m_input_capacity = 0;
        std::int16_t* m_output = nullptr;
        std::uint32_t m_output_capacity = 0;
        std::uint32_t m_output_frames = 0;
        std::uint32_t m_output_read = 0;
    };

} // namespace aura::audio
