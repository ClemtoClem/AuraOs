#include "audio/resampler.hpp"

#include <cstddef>

#include "audio/math.hpp"
#include "kernel/memory.hpp"

namespace aura::audio {

namespace {

    [[nodiscard]] std::int32_t Clamp15(std::int64_t value) {
        if (value > 32767) return 32767;
        if (value < -32768) return -32768;
        return static_cast<std::int32_t>(value);
    }

} /* namespace */

Resampler::~Resampler() {
    free(m_buffer);
    free(m_coefficients);
}

bool Resampler::Configure(const AudioSpec& source, const AudioSpec& destination,
                          ResampleQuality quality, std::uint32_t taps) {
    if (!IsValid(source) || !IsValid(destination)) {
        return false;
    }
    free(m_buffer);
    free(m_coefficients);
    m_buffer = nullptr;
    m_coefficients = nullptr;
    m_capacity = 0;
    m_frames = 0;
    m_base_index = 0;
    m_source_position = 0;
    m_source = source;
    m_destination = destination;
    m_quality = quality;
    m_taps = taps < 2 ? 2 : taps;
    if ((m_taps & 1u) != 0) ++m_taps;
    if (m_taps > 32) m_taps = 32;
    m_step = (static_cast<std::uint64_t>(source.sample_rate) << 32) /
             destination.sample_rate;
    if (!Reserve(4096)) {
        return false;
    }
    if (m_quality == ResampleQuality::Sinc) {
        PrepareCoefficients();
        if (m_coefficients == nullptr) {
            return false;
        }
    }
    return true;
}

bool Resampler::Reserve(std::uint32_t frames) {
    if (frames <= m_capacity) return true;
    std::uint32_t capacity = m_capacity == 0 ? 4096 : m_capacity;
    while (capacity < frames) capacity <<= 1;
    const std::uint32_t samples = capacity * m_source.channels;
    auto* buffer = static_cast<std::int16_t*>(
        malloc(static_cast<std::size_t>(samples) * sizeof(std::int16_t)));
    if (buffer == nullptr) return false;
    if (m_buffer != nullptr && m_frames != 0) {
        memcpy(buffer, m_buffer,
               static_cast<std::size_t>(m_frames) * m_source.channels *
                   sizeof(std::int16_t));
    }
    free(m_buffer);
    m_buffer = buffer;
    m_capacity = capacity;
    return true;
}

void Resampler::PrepareCoefficients() {
    const std::uint32_t count = m_phases * m_taps;
    m_coefficients = static_cast<std::int16_t*>(
        malloc(static_cast<std::size_t>(count) * sizeof(std::int16_t)));
    if (m_coefficients == nullptr) return;
    const std::int32_t half = static_cast<std::int32_t>(m_taps / 2);
    for (std::uint32_t phase = 0; phase < m_phases; ++phase) {
        const std::int32_t fraction = static_cast<std::int32_t>(
            (static_cast<std::uint64_t>(phase) * math::Q15_ONE) / m_phases);
        std::int64_t sum = 0;
        for (std::uint32_t tap = 0; tap < m_taps; ++tap) {
            const std::int32_t x = ((static_cast<std::int32_t>(tap) - half)
                                        << 15) -
                                   fraction;
            const std::int32_t angle = math::MulQ15(x, math::PI_Q15);
            const std::int32_t sinc =
                angle == 0 ? math::Q15_ONE : math::DivQ15(math::SinQ15(angle), angle);
            const std::int32_t window_angle =
                math::DivQ15(static_cast<std::int32_t>(
                                 (static_cast<std::int64_t>(math::TWO_PI_Q15) * tap) /
                                 (m_taps - 1)),
                             math::Q15_ONE);
            const std::int32_t window =
                (math::Q15_ONE - math::CosQ15(window_angle)) / 2;
            const std::int32_t coefficient = math::MulQ15(sinc, window);
            m_coefficients[phase * m_taps + tap] =
                static_cast<std::int16_t>(Clamp15(coefficient));
            sum += coefficient;
        }
        if (sum != 0) {
            for (std::uint32_t tap = 0; tap < m_taps; ++tap) {
                const std::int64_t normalized =
                    (static_cast<std::int64_t>(
                         m_coefficients[phase * m_taps + tap]) *
                     math::Q15_ONE) / sum;
                m_coefficients[phase * m_taps + tap] =
                    static_cast<std::int16_t>(Clamp15(normalized));
            }
        }
    }
}

void Resampler::Reset() {
    m_frames = 0;
    m_base_index = 0;
    m_source_position = 0;
}

std::int32_t Resampler::SourceSample(std::int64_t index,
                                     std::uint8_t channel) const {
    if (index < m_base_index ||
        index >= m_base_index + static_cast<std::int64_t>(m_frames)) {
        return 0;
    }
    const std::int64_t offset = index - m_base_index;
    return m_buffer[offset * m_source.channels + channel];
}

std::uint32_t Resampler::InputFramesFor(std::uint32_t output_frames) const {
    if (m_destination.sample_rate == 0) return 0;
    return static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(output_frames) * m_source.sample_rate +
         m_destination.sample_rate - 1) /
        m_destination.sample_rate);
}

std::uint32_t Resampler::Process(const std::int16_t* input,
                                 std::uint32_t input_frames,
                                 std::int16_t* output,
                                 std::uint32_t output_capacity, bool end) {
    if (m_buffer == nullptr || output == nullptr || output_capacity == 0) {
        return 0;
    }
    if (input_frames != 0) {
        if (input == nullptr) return 0;
        if (!Reserve(m_frames + input_frames)) return 0;
        memcpy(m_buffer + static_cast<std::size_t>(m_frames) * m_source.channels,
               input,
               static_cast<std::size_t>(input_frames) * m_source.channels *
                   sizeof(std::int16_t));
        m_frames += input_frames;
    }
    const std::int64_t end_index = m_base_index + m_frames;
    const std::int32_t half = static_cast<std::int32_t>(m_taps / 2);
    std::uint32_t produced = 0;
    const std::uint8_t channels = m_destination.channels;

    auto source_frame = [this](std::int64_t index, std::int16_t* frame) {
        for (std::uint8_t channel = 0; channel < m_source.channels; ++channel) {
            frame[channel] = static_cast<std::int16_t>(SourceSample(index, channel));
        }
    };
    std::int16_t frame0[8]{};
    std::int16_t frame1[8]{};
    std::int16_t converted0[8]{};
    std::int16_t converted1[8]{};

    while (produced < output_capacity) {
        const std::int64_t base = static_cast<std::int64_t>(m_source_position >> 32);
        if (m_quality == ResampleQuality::Linear) {
            if (base >= end_index) break;
            if (base + 1 >= end_index && !end) break;
            source_frame(base, frame0);
            ConvertChannels(frame0, m_source.channels, converted0, channels, 1);
            if (base + 1 < end_index) {
                source_frame(base + 1, frame1);
                ConvertChannels(frame1, m_source.channels, converted1, channels, 1);
            } else {
                for (std::uint8_t channel = 0; channel < channels; ++channel) {
                    converted1[channel] = converted0[channel];
                }
            }
            const std::uint32_t fraction =
                static_cast<std::uint32_t>(m_source_position);
            for (std::uint8_t channel = 0; channel < channels; ++channel) {
                const std::int64_t value =
                    (static_cast<std::int64_t>(converted0[channel]) *
                         (0x1'0000'0000ll - fraction) +
                     static_cast<std::int64_t>(converted1[channel]) * fraction) >>
                    32;
                output[static_cast<std::size_t>(produced) * channels + channel] =
                    static_cast<std::int16_t>(Clamp15(value));
            }
        } else {
            const std::uint32_t phase = static_cast<std::uint32_t>(
                (static_cast<std::uint64_t>(
                     static_cast<std::uint32_t>(m_source_position)) *
                 m_phases) >> 32);
            const std::uint32_t phase_index = phase < m_phases ? phase : m_phases - 1;
            if (base + half >= end_index && !end) break;
            std::int32_t accumulator[8]{};
            for (std::int32_t tap = 0; tap < static_cast<std::int32_t>(m_taps); ++tap) {
                const std::int64_t index = base - half + tap;
                source_frame(index, frame0);
                ConvertChannels(frame0, m_source.channels, converted0, channels, 1);
                const std::int32_t coefficient =
                    m_coefficients[phase_index * m_taps + static_cast<std::uint32_t>(tap)];
                for (std::uint8_t channel = 0; channel < channels; ++channel) {
                    accumulator[channel] +=
                        static_cast<std::int32_t>(converted0[channel]) * coefficient;
                }
            }
            for (std::uint8_t channel = 0; channel < channels; ++channel) {
                output[static_cast<std::size_t>(produced) * channels + channel] =
                    static_cast<std::int16_t>(Clamp15(accumulator[channel] >> 15));
            }
        }
        m_source_position += m_step;
        ++produced;
    }

    // Ne garder que l'historique encore utile. Sans cela, un flux long
    // ferait croître le tampon indéfiniment.
    const std::int64_t keep_from = static_cast<std::int64_t>(m_source_position >> 32) -
                                   (half + 2);
    if (keep_from > m_base_index) {
        const std::int64_t drop = keep_from - m_base_index;
        if (drop >= static_cast<std::int64_t>(m_frames)) {
            m_frames = 0;
            m_base_index = keep_from;
        } else {
            const std::uint32_t remaining = m_frames - static_cast<std::uint32_t>(drop);
            memmove(m_buffer, m_buffer + static_cast<std::size_t>(drop) * m_source.channels,
                    static_cast<std::size_t>(remaining) * m_source.channels *
                        sizeof(std::int16_t));
            m_frames = remaining;
            m_base_index = keep_from;
        }
    }
    return produced;
}

} // namespace aura::audio
