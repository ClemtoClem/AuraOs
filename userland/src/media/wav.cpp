#include "media/wav.hpp"

namespace aura::media {

namespace {

    constexpr std::uint32_t OUTPUT_RATE = 48'000;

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

} /* namespace */

bool WavDecoder::Open(const std::uint8_t* data, std::size_t size) {
    m_data = data;
    m_size = size;
    m_info = WavInfo{};

    if (data == nullptr || size < 12 ||
        data[0] != 'R' || data[1] != 'I' || data[2] != 'F' || data[3] != 'F' ||
        data[8] != 'W' || data[9] != 'A' || data[10] != 'V' || data[11] != 'E') {
        m_info.error = "en-tete RIFF/WAVE absent";
        return false;
    }

    std::size_t offset = 12;
    std::uint16_t format = 0;
    std::uint16_t channels = 0;
    std::uint16_t bits = 0;
    std::uint32_t rate = 0;
    std::uint16_t block_align = 0;
    const std::uint8_t* sample_data = nullptr;
    std::uint64_t sample_bytes = 0;

    while (offset + 8 <= size) {
        const std::uint8_t* header = data + offset;
        const std::uint32_t chunk_size = Read32(header + 4);
        const std::size_t payload = offset + 8;
        if (chunk_size > size - payload) {
            m_info.error = "bloc WAV tronque";
            return false;
        }

        if (header[0] == 'f' && header[1] == 'm' && header[2] == 't' &&
            header[3] == ' ') {
            if (chunk_size < 16) {
                m_info.error = "bloc fmt trop court";
                return false;
            }
            format     = Read16(data + payload);
            channels   = Read16(data + payload + 2);
            rate       = Read32(data + payload + 4);
            block_align = Read16(data + payload + 12);
            bits       = Read16(data + payload + 14);
            if (format == 0xFFFE && chunk_size >= 40) {
                // WAVE_FORMAT_EXTENSIBLE : le sous-format GUID commence a +24.
                format = Read16(data + payload + 24);
            }
        } else if (header[0] == 'd' && header[1] == 'a' && header[2] == 't' &&
                   header[3] == 'a') {
            sample_data = data + payload;
            sample_bytes = chunk_size;
        }

        const std::uint64_t next = static_cast<std::uint64_t>(payload) + chunk_size;
        if (next > size) {
            m_info.error = "bloc WAV depasse le fichier";
            return false;
        }
        offset = static_cast<std::size_t>(next);
        if ((offset & 1u) != 0) {
            ++offset; // les blocs RIFF sont alignes sur deux octets.
        }
    }

    if (format != 1 || channels == 0 || channels > 2 || rate == 0 ||
        (bits != 8 && bits != 16 && bits != 24 && bits != 32) ||
        sample_data == nullptr || sample_bytes == 0) {
        m_info.error = "WAV PCM non supporte";
        return false;
    }

    const std::uint16_t expected_align =
        static_cast<std::uint16_t>(channels) * (bits / 8u);
    if (block_align != expected_align) {
        m_info.error = "alignement de bloc WAV invalide";
        return false;
    }

    m_info.sample_rate = rate;
    m_info.channels = channels;
    m_info.bits = bits;
    m_info.data_offset = static_cast<std::uint64_t>(sample_data - data);
    m_info.data_bytes = sample_bytes;
    m_info.total_frames_48k =
        (sample_bytes / block_align) * OUTPUT_RATE / rate;
    m_info.valid = true;
    m_info.error = "";
    m_block_align = block_align;
    m_source_frames = sample_bytes / block_align;
    m_source_step = (static_cast<std::uint64_t>(rate) << 32) / OUTPUT_RATE;
    m_source_position = 0;
    return true;
}

bool WavDecoder::ReadSourceFrame(std::uint64_t index, std::int16_t& left,
                                 std::int16_t& right) const {
    if (!m_info.valid || index >= m_source_frames || m_data == nullptr) {
        return false;
    }

    const std::uint8_t* frame = m_data + m_info.data_offset + index * m_block_align;
    const std::uint16_t bits = m_info.bits;
    const std::size_t bytes = bits / 8u;

    std::int32_t first = 0;
    std::int32_t second = 0;
    const auto decode = [bits, bytes](const std::uint8_t* source) -> std::int32_t {
        if (bits == 8) {
            return (static_cast<std::int32_t>(source[0]) - 128) << 8;
        }
        if (bits == 16) {
            return static_cast<std::int16_t>(Read16(source));
        }
        if (bits == 24) {
            const std::int32_t value =
                static_cast<std::int32_t>(source[0]) |
                (static_cast<std::int32_t>(source[1]) << 8) |
                (static_cast<std::int32_t>(source[2]) << 16);
            return (value & 0x800000) != 0 ? (value | ~0xFFFFFF) >> 8 : value >> 8;
        }
        return static_cast<std::int32_t>(Read32(source)) >> 16;
    };

    first = decode(frame);
    if (m_info.channels == 1) {
        second = first;
    } else {
        second = decode(frame + bytes);
    }

    left = static_cast<std::int16_t>(first);
    right = static_cast<std::int16_t>(second);
    return true;
}

std::uint32_t WavDecoder::Read(std::int16_t* output, std::uint32_t frames) {
    if (!m_info.valid || output == nullptr || frames == 0) {
        return 0;
    }

    std::uint32_t produced = 0;
    while (produced < frames) {
        const std::uint64_t source_index = m_source_position >> 32;
        if (source_index >= m_source_frames) {
            break;
        }

        std::int16_t left0 = 0, right0 = 0;
        std::int16_t left1 = 0, right1 = 0;
        if (!ReadSourceFrame(source_index, left0, right0)) {
            break;
        }
        if (source_index + 1 < m_source_frames) {
            (void)ReadSourceFrame(source_index + 1, left1, right1);
        } else {
            left1 = left0;
            right1 = right0;
        }

        const std::uint32_t fraction = static_cast<std::uint32_t>(m_source_position);
        const std::int64_t left =
            (static_cast<std::int64_t>(left0) * (0x1'0000'0000ll - fraction) +
             static_cast<std::int64_t>(left1) * fraction) >>
            32;
        const std::int64_t right =
            (static_cast<std::int64_t>(right0) * (0x1'0000'0000ll - fraction) +
             static_cast<std::int64_t>(right1) * fraction) >>
            32;

        output[produced * 2] = static_cast<std::int16_t>(left);
        output[produced * 2 + 1] = static_cast<std::int16_t>(right);
        ++produced;
        m_source_position += m_source_step;
    }
    return produced;
}

void WavDecoder::Rewind() {
    m_source_position = 0;
}

std::uint32_t WavDecoder::RemainingMs() const {
    if (!m_info.valid || m_info.sample_rate == 0) {
        return 0;
    }
    const std::uint64_t position = m_source_position >> 32;
    if (position >= m_source_frames) {
        return 0;
    }
    const std::uint64_t remaining = m_source_frames - position;
    return static_cast<std::uint32_t>(
        (remaining * 1000u) / m_info.sample_rate);
}

} /* namespace aura::media */
