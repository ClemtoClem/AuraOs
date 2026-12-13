#pragma once

/**
 * @file resampler.hpp
 * @brief Rééchantillonneur et convertisseur de canaux streaming.
 *
 * Deux qualités sont disponibles :
 * - `Linear` : interpolation linéaire, sans état précalculé ;
 * - `Sinc` : fenêtre de Hann sur 16 taps, coefficients Q15 précalculés.
 *
 * L'objet conserve l'historique nécessaire entre deux appels : un flux peut
 * être alimenté par petits blocs sans discontinuité audible.
 */

#include <cstdint>

#include "audio/format.hpp"

namespace aura::audio {

    enum class ResampleQuality : std::uint8_t {
        Linear,
        Sinc,
    };

    class Resampler {
    public:
        Resampler() = default;
        ~Resampler();
        Resampler(const Resampler&) = delete;
        Resampler& operator=(const Resampler&) = delete;

        [[nodiscard]] bool Configure(const AudioSpec& source,
                                     const AudioSpec& destination,
                                     ResampleQuality quality = ResampleQuality::Linear,
                                     std::uint32_t taps = 16);
        void Reset();

        /**
         * @brief Ajoute des trames sources et produit des trames S16.
         * @param end Dernier bloc : les échantillons manquants sont traités
         *            comme du silence, ce qui vide l'historique.
         * @returns Le nombre de trames écrites dans `output`.
         */
        [[nodiscard]] std::uint32_t Process(const std::int16_t* input,
                                            std::uint32_t input_frames,
                                            std::int16_t* output,
                                            std::uint32_t output_capacity,
                                            bool end = false);

        [[nodiscard]] const AudioSpec& Source() const { return m_source; }
        [[nodiscard]] const AudioSpec& Destination() const { return m_destination; }
        [[nodiscard]] std::uint32_t InputFramesFor(std::uint32_t output_frames) const;
        [[nodiscard]] std::uint32_t BufferedFrames() const { return m_frames; }

    private:
        [[nodiscard]] bool Reserve(std::uint32_t frames);
        void PrepareCoefficients();
        [[nodiscard]] std::int32_t SourceSample(std::int64_t index,
                                                std::uint8_t channel) const;

        AudioSpec     m_source{};
        AudioSpec     m_destination{};
        ResampleQuality m_quality = ResampleQuality::Linear;
        std::int16_t* m_buffer = nullptr;
        std::uint32_t m_capacity = 0;
        std::uint32_t m_frames = 0;
        std::int64_t  m_base_index = 0;
        std::uint64_t m_source_position = 0; ///< 32.32, en trames sources.
        std::uint64_t m_step = 0;
        std::uint32_t m_taps = 16;
        std::int16_t* m_coefficients = nullptr;
        std::uint32_t m_phases = 64;
    };

} // namespace aura::audio
