#include "audio/stream.hpp"

#include "kernel/memory.hpp"

namespace aura::audio {

AudioStream::~AudioStream() {
    free(m_input);
    free(m_output);
}

bool AudioStream::Configure(const AudioSpec& source, const AudioSpec& destination,
                            ResampleQuality quality) {
    if (!IsValid(source) || !IsValid(destination)) return false;
    m_source = source;
    m_destination = destination;
    if (!m_resampler.Configure(source, destination, quality)) return false;
    free(m_input);
    free(m_output);
    m_input = nullptr;
    m_input_capacity = 0;
    m_output = nullptr;
    m_output_capacity = 0;
    m_output_frames = 0;
    m_output_read = 0;
    return Reserve(4096);
}

bool AudioStream::Reserve(std::uint32_t frames) {
    if (frames <= m_output_capacity) return true;
    std::uint32_t capacity = m_output_capacity == 0 ? 4096 : m_output_capacity;
    while (capacity < frames) capacity <<= 1;
    auto* output = static_cast<std::int16_t*>(
        malloc(static_cast<std::size_t>(capacity) * m_destination.channels *
               sizeof(std::int16_t)));
    if (output == nullptr) return false;
    if (m_output != nullptr && m_output_frames > m_output_read) {
        const std::uint32_t remaining = m_output_frames - m_output_read;
        memcpy(output,
               m_output + static_cast<std::size_t>(m_output_read) *
                              m_destination.channels,
               static_cast<std::size_t>(remaining) * m_destination.channels *
                   sizeof(std::int16_t));
        m_output_frames = remaining;
        m_output_read = 0;
    }
    free(m_output);
    m_output = output;
    m_output_capacity = capacity;
    return true;
}

bool AudioStream::Append(const std::int16_t* samples, std::uint32_t frames) {
    if (samples == nullptr || frames == 0) return true;
    if (!Reserve(m_output_frames + frames)) return false;
    memcpy(m_output + static_cast<std::size_t>(m_output_frames) *
                          m_destination.channels,
           samples,
           static_cast<std::size_t>(frames) * m_destination.channels *
               sizeof(std::int16_t));
    m_output_frames += frames;
    return true;
}

bool AudioStream::Put(const void* data, std::size_t bytes) {
    if (data == nullptr || !IsValid(m_source) || !IsValid(m_destination)) {
        return false;
    }
    const std::size_t frame_bytes = BytesPerFrame(m_source);
    if (frame_bytes == 0) return false;
    const std::uint32_t frames = static_cast<std::uint32_t>(bytes / frame_bytes);
    if (frames == 0) return true;
    if (frames > m_input_capacity) {
        std::uint32_t capacity = m_input_capacity == 0 ? 4096 : m_input_capacity;
        while (capacity < frames) capacity <<= 1;
        auto* input = static_cast<std::int16_t*>(malloc(
            static_cast<std::size_t>(capacity) * m_source.channels *
            sizeof(std::int16_t)));
        if (input == nullptr) return false;
        free(m_input);
        m_input = input;
        m_input_capacity = capacity;
    }
    ConvertFormat(data, m_source.format, m_input, SampleFormat::S16,
                  m_source.channels, frames);

    const std::uint32_t estimated = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(frames) * m_destination.sample_rate) /
        m_source.sample_rate) + 64;
    if (!Reserve(m_output_frames + estimated)) return false;
    const std::uint32_t room = m_output_capacity - m_output_frames;
    std::uint32_t produced = m_resampler.Process(
        m_input, frames,
        m_output + static_cast<std::size_t>(m_output_frames) * m_destination.channels,
        room, false);
    if (produced == 0) {
        // Un bloc source plus court que l'historique du filtre ne produit rien
        // tout de suite : c'est normal, le prochain Put completera.
        return true;
    }
    m_output_frames += produced;
    return true;
}

std::uint32_t AudioStream::Get(void* data, std::uint32_t frames) {
    if (data == nullptr || frames == 0) return 0;
    const std::uint32_t available = m_output_frames - m_output_read;
    const std::uint32_t take = frames < available ? frames : available;
    if (take == 0) return 0;
    const std::int16_t* source =
        m_output + static_cast<std::size_t>(m_output_read) * m_destination.channels;
    if (m_destination.format == SampleFormat::S16) {
        memcpy(data, source,
               static_cast<std::size_t>(take) * m_destination.channels *
                   sizeof(std::int16_t));
    } else {
        ConvertFormat(source, SampleFormat::S16, data, m_destination.format,
                      m_destination.channels, take);
    }
    m_output_read += take;
    if (m_output_read == m_output_frames) {
        m_output_read = 0;
        m_output_frames = 0;
    } else if (m_output_read > m_output_capacity / 2) {
        const std::uint32_t remaining = m_output_frames - m_output_read;
        memmove(m_output, source,
                static_cast<std::size_t>(remaining) * m_destination.channels *
                    sizeof(std::int16_t));
        m_output_frames = remaining;
        m_output_read = 0;
    }
    return take;
}

void AudioStream::Flush() {
    if (!IsValid(m_source) || !IsValid(m_destination)) return;
    std::int16_t tail[512 * 8]{};
    for (std::uint32_t pass = 0; pass < 16; ++pass) {
        const std::uint32_t produced = m_resampler.Process(
            nullptr, 0, tail, 512, true);
        if (produced == 0) break;
        if (!Append(tail, produced)) break;
    }
}

void AudioStream::Clear() {
    m_resampler.Reset();
    m_output_frames = 0;
    m_output_read = 0;
}

} // namespace aura::audio
