#include "audio/effects.hpp"

#include "kernel/memory.hpp"

namespace aura::audio {

namespace {

    [[nodiscard]] std::int32_t Clamp15(std::int64_t value) {
        if (value > 32767) return 32767;
        if (value < -32768) return -32768;
        return static_cast<std::int32_t>(value);
    }

    [[nodiscard]] std::int32_t Scale(std::int32_t value, std::int32_t gain) {
        return static_cast<std::int32_t>(
            (static_cast<std::int64_t>(value) * gain) >> 15);
    }

} /* namespace */

Echo::~Echo() {
    free(m_buffer);
}

bool Echo::Configure(std::uint32_t sample_rate, std::uint32_t delay_ms,
                     std::int32_t feedback_q15, std::int32_t mix_q15) {
    if (sample_rate == 0 || delay_ms == 0) return false;
    const std::uint32_t frames = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(sample_rate) * delay_ms) / 1000);
    if (frames == 0) return false;
    free(m_buffer);
    m_buffer = static_cast<std::int16_t*>(malloc(
        static_cast<std::size_t>(frames) * 8u * sizeof(std::int16_t)));
    if (m_buffer == nullptr) return false;
    memset(m_buffer, 0, static_cast<std::size_t>(frames) * 8u * sizeof(std::int16_t));
    m_delay_frames = frames;
    m_position = 0;
    m_channels = 8;
    m_feedback = math::Clamp(feedback_q15, 0, math::Q15_ONE);
    m_mix = math::Clamp(mix_q15, 0, math::Q15_ONE);
    return true;
}

void Echo::Reset() {
    if (m_buffer != nullptr) {
        memset(m_buffer, 0,
               static_cast<std::size_t>(m_delay_frames) * 8u * sizeof(std::int16_t));
    }
    m_position = 0;
}

void Echo::ProcessThunk(void* user, std::int16_t* pcm, std::uint32_t frames,
                        std::uint8_t channels, std::uint32_t /*sample_rate*/) {
    static_cast<Echo*>(user)->Process(pcm, frames, channels);
}

void Echo::Process(std::int16_t* pcm, std::uint32_t frames, std::uint8_t channels) {
    if (pcm == nullptr || m_buffer == nullptr || m_delay_frames == 0) return;
    if (channels > 8) channels = 8;
    const std::int32_t dry = math::Q15_ONE - m_mix;
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        const std::size_t base = static_cast<std::size_t>(m_position) * 8u;
        for (std::uint8_t channel = 0; channel < channels; ++channel) {
            const std::size_t index = static_cast<std::size_t>(frame) * channels + channel;
            const std::int32_t input = pcm[index];
            const std::int32_t delayed = m_buffer[base + channel];
            const std::int32_t output =
                Scale(input, dry) + Scale(delayed, m_mix);
            pcm[index] = static_cast<std::int16_t>(Clamp15(output));
            const std::int32_t feedback =
                input + Scale(delayed, m_feedback);
            m_buffer[base + channel] =
                static_cast<std::int16_t>(Clamp15(feedback));
        }
        m_position = (m_position + 1) % m_delay_frames;
    }
}

void Tremolo::Configure(std::uint32_t sample_rate, std::uint32_t rate_hz,
                        std::int32_t depth_q15) {
    m_rate = sample_rate == 0 ? 48'000 : sample_rate;
    m_oscillator.SetFrequency(rate_hz == 0 ? 1 : rate_hz, m_rate);
    m_depth = math::Clamp(depth_q15, 0, math::Q15_ONE);
}

void Tremolo::ProcessThunk(void* user, std::int16_t* pcm, std::uint32_t frames,
                           std::uint8_t channels, std::uint32_t /*sample_rate*/) {
    auto& self = *static_cast<Tremolo*>(user);
    if (pcm == nullptr) return;
    if (channels > 8) channels = 8;
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        const std::int32_t sine = self.m_oscillator.Next(math::Waveform::Sine);
        const std::int32_t lfo = (sine + math::Q15_ONE) / 2;
        const std::int32_t gain =
            math::Q15_ONE - math::MulQ15(self.m_depth, math::Q15_ONE - lfo);
        for (std::uint8_t channel = 0; channel < channels; ++channel) {
            const std::size_t index = static_cast<std::size_t>(frame) * channels + channel;
            pcm[index] = static_cast<std::int16_t>(Scale(pcm[index], gain));
        }
    }
}

void Distortion::Configure(std::int32_t drive_q15, std::int32_t mix_q15) {
    m_drive = math::Clamp(drive_q15, math::Q15_ONE / 4, 4 * math::Q15_ONE);
    m_mix = math::Clamp(mix_q15, 0, math::Q15_ONE);
}

void Distortion::ProcessThunk(void* user, std::int16_t* pcm, std::uint32_t frames,
                              std::uint8_t channels, std::uint32_t /*sample_rate*/) {
    auto& self = *static_cast<Distortion*>(user);
    if (pcm == nullptr) return;
    if (channels > 8) channels = 8;
    const std::int32_t dry = math::Q15_ONE - self.m_mix;
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        for (std::uint8_t channel = 0; channel < channels; ++channel) {
            const std::size_t index = static_cast<std::size_t>(frame) * channels + channel;
            const std::int32_t input = pcm[index];
            const std::int32_t saturated = Clamp15(
                static_cast<std::int64_t>(input) * self.m_drive >> 15);
            pcm[index] = static_cast<std::int16_t>(Clamp15(
                Scale(input, dry) + Scale(saturated, self.m_mix)));
        }
    }
}

void BiquadEffect::Configure(math::Biquad::Type type, std::uint32_t cutoff_hz,
                             std::int32_t q_q15) {
    m_type = type;
    m_cutoff = cutoff_hz;
    m_q = q_q15;
    m_configured_rate = 0;
    m_configured_channels = 0;
}

void BiquadEffect::ProcessThunk(void* user, std::int16_t* pcm, std::uint32_t frames,
                                std::uint8_t channels, std::uint32_t sample_rate) {
    static_cast<BiquadEffect*>(user)->Process(pcm, frames, channels, sample_rate);
}

void BiquadEffect::Process(std::int16_t* pcm, std::uint32_t frames, std::uint8_t channels,
                           std::uint32_t sample_rate) {
    if (pcm == nullptr || channels == 0) return;
    if (channels > 8) channels = 8;
    if (m_configured_rate != sample_rate || m_configured_channels != channels) {
        for (std::uint8_t channel = 0; channel < channels; ++channel) {
            m_filters[channel].Set(m_type, sample_rate, m_cutoff, m_q);
        }
        m_configured_rate = sample_rate;
        m_configured_channels = channels;
    }
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        for (std::uint8_t channel = 0; channel < channels; ++channel) {
            const std::size_t index = static_cast<std::size_t>(frame) * channels + channel;
            pcm[index] = static_cast<std::int16_t>(m_filters[channel].Process(pcm[index]));
        }
    }
}

} // namespace aura::audio
