#include "audio/format.hpp"

#include "kernel/memory.hpp"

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

    void Write16(std::uint8_t* data, std::uint16_t value) {
        data[0] = static_cast<std::uint8_t>(value & 0xFFu);
        data[1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    }

    void Write32(std::uint8_t* data, std::uint32_t value) {
        data[0] = static_cast<std::uint8_t>(value & 0xFFu);
        data[1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
        data[2] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
        data[3] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
    }

    [[nodiscard]] std::int32_t Clamp15(std::int64_t value) {
        if (value > 32767) return 32767;
        if (value < -32768) return -32768;
        return static_cast<std::int32_t>(value);
    }

    [[nodiscard]] std::int32_t DecodeF32(std::uint32_t bits) {
        const bool negative = (bits & 0x8000'0000u) != 0;
        const std::uint32_t exponent = (bits >> 23) & 0xFFu;
        const std::uint32_t mantissa = bits & 0x7F'FFFFu;
        if (exponent == 0) {
            // Denormaux et zero : trop faibles pour un Q15.
            return 0;
        }
        if (exponent >= 255) {
            return negative ? -32768 : 32767;
        }
        std::uint32_t value = mantissa | 0x80'0000u;
        const int shift = 135 - static_cast<int>(exponent);
        if (shift > 0) {
            if (shift >= 32) return 0;
            value >>= shift;
        } else if (shift < 0) {
            if (shift <= -16) return negative ? -32768 : 32767;
            value <<= -shift;
        }
        if (value > 32767u) value = 32767u;
        return negative ? -static_cast<std::int32_t>(value)
                        : static_cast<std::int32_t>(value);
    }

    [[nodiscard]] std::uint32_t EncodeF32(std::int32_t value) {
        if (value == 0) return 0;
        const bool negative = value < 0;
        std::uint32_t magnitude = static_cast<std::uint32_t>(negative ? -value : value);
        if (magnitude > 32768u) magnitude = 32768u;
        int highest = 0;
        for (int bit = 15; bit >= 0; --bit) {
            if ((magnitude & (1u << bit)) != 0) {
                highest = bit;
                break;
            }
        }
        const int shift = 23 - highest;
        const std::uint32_t mantissa = (magnitude << shift) & 0x7F'FFFFu;
        const std::uint32_t exponent = static_cast<std::uint32_t>(135 - shift);
        return (negative ? 0x8000'0000u : 0u) | (exponent << 23) | mantissa;
    }

    [[nodiscard]] std::int32_t ChannelSample(const std::int16_t* frame,
                                             std::uint8_t channels,
                                             std::uint8_t destination_channel) {
        if (channels == 1) return frame[0];
        if (destination_channel >= channels) {
            if (channels == 2) return frame[0]; // extension : recopie du gauche
            return 0;
        }
        return frame[destination_channel];
    }

} /* namespace */

bool IsValid(const AudioSpec& spec) {
    if (spec.format == SampleFormat::Unknown || spec.sample_rate == 0 ||
        spec.sample_rate > 768'000) {
        return false;
    }
    return spec.channels == 1 || spec.channels == 2 || spec.channels == 4 ||
           spec.channels == 6 || spec.channels == 8;
}

std::uint32_t BytesPerSample(SampleFormat format) {
    switch (format) {
    case SampleFormat::U8:
    case SampleFormat::S8:
        return 1;
    case SampleFormat::S16:
        return 2;
    case SampleFormat::S32:
    case SampleFormat::F32:
        return 4;
    case SampleFormat::Unknown:
        return 0;
    }
    return 0;
}

std::uint32_t BytesPerFrame(const AudioSpec& spec) {
    return BytesPerSample(spec.format) * spec.channels;
}

std::uint64_t FramesToBytes(const AudioSpec& spec, std::uint32_t frames) {
    return static_cast<std::uint64_t>(BytesPerFrame(spec)) * frames;
}

std::uint32_t MsToFrames(const AudioSpec& spec, std::uint32_t milliseconds) {
    return static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(milliseconds) * spec.sample_rate) / 1000);
}

std::uint32_t FramesToMs(const AudioSpec& spec, std::uint32_t frames) {
    if (spec.sample_rate == 0) return 0;
    return static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(frames) * 1000) / spec.sample_rate);
}

std::int32_t DecodeSample(const void* data, SampleFormat format,
                          std::uint64_t index) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    switch (format) {
    case SampleFormat::U8:
        return (static_cast<std::int32_t>(bytes[index]) - 128) << 8;
    case SampleFormat::S8:
        return static_cast<std::int8_t>(bytes[index]) << 8;
    case SampleFormat::S16:
        return static_cast<std::int16_t>(Read16(bytes + index * 2));
    case SampleFormat::S32:
        return static_cast<std::int32_t>(Read32(bytes + index * 4)) >> 16;
    case SampleFormat::F32:
        return DecodeF32(Read32(bytes + index * 4));
    case SampleFormat::Unknown:
        return 0;
    }
    return 0;
}

void EncodeSample(void* data, SampleFormat format, std::uint64_t index,
                  std::int32_t value) {
    auto* bytes = static_cast<std::uint8_t*>(data);
    value = Clamp15(value);
    switch (format) {
    case SampleFormat::U8:
        bytes[index] = static_cast<std::uint8_t>(Clamp15((value >> 8) + 128));
        break;
    case SampleFormat::S8:
        bytes[index] = static_cast<std::uint8_t>(
            static_cast<std::int8_t>(Clamp15(value >> 8)));
        break;
    case SampleFormat::S16:
        Write16(bytes + index * 2, static_cast<std::uint16_t>(value));
        break;
    case SampleFormat::S32:
        Write32(bytes + index * 4,
                static_cast<std::uint32_t>(value) << 16);
        break;
    case SampleFormat::F32:
        Write32(bytes + index * 4, EncodeF32(value));
        break;
    case SampleFormat::Unknown:
        break;
    }
}

void ConvertChannels(const std::int16_t* source, std::uint8_t source_channels,
                     std::int16_t* destination, std::uint8_t destination_channels,
                     std::uint32_t frames) {
    if (source == nullptr || destination == nullptr || source_channels == 0 ||
        destination_channels == 0) {
        return;
    }
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        const std::int16_t* input = source + frame * source_channels;
        std::int16_t* output = destination + frame * destination_channels;
        if (source_channels == destination_channels) {
            for (std::uint8_t channel = 0; channel < source_channels; ++channel) {
                output[channel] = input[channel];
            }
            continue;
        }
        if (destination_channels == 1) {
            std::int64_t sum = 0;
            for (std::uint8_t channel = 0; channel < source_channels; ++channel) {
                sum += input[channel];
            }
            output[0] = static_cast<std::int16_t>(Clamp15(sum / source_channels));
            continue;
        }
        if (source_channels == 1) {
            for (std::uint8_t channel = 0; channel < destination_channels; ++channel) {
                output[channel] = input[0];
            }
            continue;
        }
        if (destination_channels == 2) {
            std::int64_t left = 0;
            std::int64_t right = 0;
            if (source_channels == 4) {
                left = (input[0] + input[2]) / 2;
                right = (input[1] + input[3]) / 2;
            } else if (source_channels == 6) {
                left = input[0] + input[2] / 2 + input[4] / 2;
                right = input[1] + input[2] / 2 + input[5] / 2;
            } else if (source_channels == 8) {
                left = input[0] + input[2] / 2 + input[4] / 2 + input[6] / 2;
                right = input[1] + input[2] / 2 + input[5] / 2 + input[7] / 2;
            } else {
                left = ChannelSample(input, source_channels, 0);
                right = ChannelSample(input, source_channels, 1);
            }
            output[0] = static_cast<std::int16_t>(Clamp15(left));
            output[1] = static_cast<std::int16_t>(Clamp15(right));
            continue;
        }
        if (source_channels == 2) {
            for (std::uint8_t channel = 0; channel < destination_channels; ++channel) {
                output[channel] = input[channel & 1u];
            }
            continue;
        }
        for (std::uint8_t channel = 0; channel < destination_channels; ++channel) {
            output[channel] = static_cast<std::int16_t>(
                ChannelSample(input, source_channels, channel));
        }
    }
}

void ConvertFormat(const void* source, SampleFormat source_format,
                   void* destination, SampleFormat destination_format,
                   std::uint8_t channels, std::uint32_t frames) {
    if (source == nullptr || destination == nullptr || channels == 0) return;
    const std::uint64_t samples = static_cast<std::uint64_t>(frames) * channels;
    for (std::uint64_t sample = 0; sample < samples; ++sample) {
        EncodeSample(destination, destination_format, sample,
                     DecodeSample(source, source_format, sample));
    }
}

void Convert(const void* source, const AudioSpec& source_spec,
             void* destination, const AudioSpec& destination_spec,
             std::uint32_t frames) {
    if (!IsValid(source_spec) || !IsValid(destination_spec) ||
        source == nullptr || destination == nullptr || frames == 0) {
        return;
    }
    if (source_spec.format == destination_spec.format &&
        source_spec.channels == destination_spec.channels) {
        memcpy(destination, source,
               static_cast<std::size_t>(FramesToBytes(source_spec, frames)));
        return;
    }

    std::int16_t frame[8]{};
    std::int16_t converted[8]{};
    for (std::uint32_t index = 0; index < frames; ++index) {
        for (std::uint8_t channel = 0; channel < source_spec.channels; ++channel) {
            frame[channel] = static_cast<std::int16_t>(
                DecodeSample(source, source_spec.format,
                             static_cast<std::uint64_t>(index) *
                                     source_spec.channels + channel));
        }
        ConvertChannels(frame, source_spec.channels, converted,
                        destination_spec.channels, 1);
        for (std::uint8_t channel = 0; channel < destination_spec.channels; ++channel) {
            EncodeSample(destination, destination_spec.format,
                         static_cast<std::uint64_t>(index) *
                                 destination_spec.channels + channel,
                         converted[channel]);
        }
    }
}

} // namespace aura::audio
