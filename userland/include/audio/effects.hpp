#pragma once

/**
 * @file effects.hpp
 * @brief Effets intégrés, prêts à attacher à une piste ou un groupe.
 *
 * Les objets conservent leur état (ligne de retard, filtre, phase LFO). Ils
 * restent la propriété de l'application, qui doit les garder en vie aussi
 * longtemps que l'effet est référencé par le mélangeur.
 */

#include <cstdint>

#include "audio/effect.hpp"
#include "audio/math.hpp"

namespace aura::audio {

    /// Écho à ligne de retard circulaire.
    class Echo {
    public:
        Echo() = default;
        ~Echo();
        Echo(const Echo&) = delete;
        Echo& operator=(const Echo&) = delete;

        [[nodiscard]] bool Configure(std::uint32_t sample_rate,
                                     std::uint32_t delay_ms,
                                     std::int32_t feedback_q15 = 16384,
                                     std::int32_t mix_q15 = 16384);
        void Reset();
        [[nodiscard]] Effect MakeEffect() { return Effect{&Echo::ProcessThunk, this, true}; }

    private:
        static void ProcessThunk(void* user, std::int16_t* pcm, std::uint32_t frames,
                                 std::uint8_t channels, std::uint32_t sample_rate);
        void Process(std::int16_t* pcm, std::uint32_t frames, std::uint8_t channels);

        std::int16_t* m_buffer = nullptr;
        std::uint32_t m_delay_frames = 0;
        std::uint32_t m_position = 0;
        std::uint8_t  m_channels = 2;
        std::int32_t  m_feedback = 16384;
        std::int32_t  m_mix = 16384;
    };

    /// Trémolo sinusoïdal.
    class Tremolo {
    public:
        void Configure(std::uint32_t sample_rate, std::uint32_t rate_hz,
                       std::int32_t depth_q15);
        [[nodiscard]] Effect MakeEffect() { return Effect{&Tremolo::ProcessThunk, this, true}; }

    private:
        static void ProcessThunk(void* user, std::int16_t* pcm, std::uint32_t frames,
                                 std::uint8_t channels, std::uint32_t sample_rate);
        math::Oscillator m_oscillator{};
        std::int32_t m_depth = 16384;
        std::uint32_t m_rate = 48'000;
    };

    /// Saturation douce avec mélange sec/effet.
    class Distortion {
    public:
        void Configure(std::int32_t drive_q15, std::int32_t mix_q15);
        [[nodiscard]] Effect MakeEffect() {
            return Effect{&Distortion::ProcessThunk, this, true};
        }

    private:
        static void ProcessThunk(void* user, std::int16_t* pcm, std::uint32_t frames,
                                 std::uint8_t channels, std::uint32_t sample_rate);
        std::int32_t m_drive = 65536;
        std::int32_t m_mix = 32768;
    };

    /// Filtre biquad appliqué à chaque canal.
    class BiquadEffect {
    public:
        void Configure(math::Biquad::Type type, std::uint32_t cutoff_hz,
                       std::int32_t q_q15 = 23170);
        [[nodiscard]] Effect MakeEffect() {
            return Effect{&BiquadEffect::ProcessThunk, this, true};
        }

    private:
        static void ProcessThunk(void* user, std::int16_t* pcm, std::uint32_t frames,
                                 std::uint8_t channels, std::uint32_t sample_rate);
        void Process(std::int16_t* pcm, std::uint32_t frames, std::uint8_t channels,
                     std::uint32_t sample_rate);
        math::Biquad m_filters[8]{};
        math::Biquad::Type m_type = math::Biquad::Type::LowPass;
        std::uint32_t m_cutoff = 8000;
        std::int32_t m_q = 23170;
        std::uint32_t m_configured_rate = 0;
        std::uint8_t m_configured_channels = 0;
    };

} // namespace aura::audio
