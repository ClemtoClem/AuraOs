#include "audio/mixer.hpp"

#include <cstddef>

#include "audio/math.hpp"
#include "kernel/memory.hpp"
#include "sys/abi.hpp"

namespace aura::audio {

namespace {

    constexpr std::uint32_t PUMP_MAX_FRAMES = 4096;

    [[nodiscard]] std::int32_t ClampGain(std::int32_t gain) {
        if (gain < 0) return 0;
        if (gain > 4 * math::Q15_ONE) return 4 * math::Q15_ONE;
        return gain;
    }

    [[nodiscard]] std::int32_t Scale(std::int32_t value, std::int32_t gain) {
        return static_cast<std::int32_t>(
            (static_cast<std::int64_t>(value) * gain) >> 15);
    }

    [[nodiscard]] std::int32_t Clamp15(std::int64_t value) {
        if (value > 32767) return 32767;
        if (value < -32768) return -32768;
        return static_cast<std::int32_t>(value);
    }

} /* namespace */

Mixer::~Mixer() {
    Shutdown();
}

bool Mixer::Configure(const AudioSpec& output, std::uint32_t tracks) {
    if (output.format != SampleFormat::S16 ||
        (output.channels != 1 && output.channels != 2) ||
        output.sample_rate == 0 || output.sample_rate > 192'000 ||
        tracks == 0 || tracks > MAX_MIX_TRACKS) {
        return false;
    }
    Shutdown();
    m_output = output;
    m_track_count = tracks;
    m_master_gain = math::Q15_ONE;
    m_post = nullptr;
    m_post_user = nullptr;
    m_next_channel = 0;
    for (std::size_t index = 0; index < MAX_MIX_GROUPS; ++index) {
        m_groups[index] = Group{};
    }
    return EnsureScratch(2048);
}

void Mixer::Shutdown() {
    if (m_device_ready) {
        (void)aura::kernel::sys::AudioStop();
        m_device_ready = false;
    }
    for (std::size_t index = 0; index < m_track_count; ++index) {
        Track& track = m_tracks[index];
        track.sound = nullptr;
        track.state = TrackState::Stopped;
        track.resampler_ready = false;
        track.source_cursor = 0;
        track.effect_count = 0;
        track.finished_called = false;
        track.resampler.Reset();
    }
    m_track_count = 0;
    ReleaseScratch();
}

void Mixer::ReleaseScratch() {
    free(m_track_scratch);
    free(m_source_scratch);
    free(m_master_scratch);
    free(m_group_scratch);
    free(m_effect_scratch);
    free(m_pump_scratch);
    m_track_scratch = nullptr;
    m_source_scratch = nullptr;
    m_master_scratch = nullptr;
    m_group_scratch = nullptr;
    m_effect_scratch = nullptr;
    m_pump_scratch = nullptr;
    m_scratch_frames = 0;
}

bool Mixer::EnsureScratch(std::uint32_t frames) {
    if (frames == 0 || frames > 16'384) return false;
    if (frames <= m_scratch_frames) return true;
    const std::uint32_t channels = m_output.channels;
    const std::size_t samples = static_cast<std::size_t>(frames) * channels;
    auto* track = static_cast<std::int16_t*>(malloc(samples * sizeof(std::int16_t)));
    auto* source = static_cast<std::int16_t*>(
        malloc(static_cast<std::size_t>(frames) * 8u * sizeof(std::int16_t)));
    auto* master = static_cast<std::int32_t*>(
        malloc(samples * sizeof(std::int32_t)));
    auto* group = static_cast<std::int32_t*>(
        malloc(samples * sizeof(std::int32_t)));
    auto* effect = static_cast<std::int16_t*>(
        malloc(samples * sizeof(std::int16_t)));
    auto* pump = static_cast<std::int16_t*>(
        malloc(static_cast<std::size_t>(PUMP_MAX_FRAMES) * channels *
               sizeof(std::int16_t)));
    if (track == nullptr || source == nullptr || master == nullptr ||
        group == nullptr || effect == nullptr || pump == nullptr) {
        free(track);
        free(source);
        free(master);
        free(group);
        free(effect);
        free(pump);
        return false;
    }
    free(m_track_scratch);
    free(m_source_scratch);
    free(m_master_scratch);
    free(m_group_scratch);
    free(m_effect_scratch);
    free(m_pump_scratch);
    m_track_scratch = track;
    m_source_scratch = source;
    m_master_scratch = master;
    m_group_scratch = group;
    m_effect_scratch = effect;
    m_pump_scratch = pump;
    m_scratch_frames = frames;
    return true;
}

bool Mixer::ValidTrack(int track) const {
    return track >= 0 && static_cast<std::uint32_t>(track) < m_track_count;
}

bool Mixer::ValidGroup(int group) const {
    return group >= 0 && static_cast<std::size_t>(group) < MAX_MIX_GROUPS &&
           m_groups[group].active;
}

bool Mixer::ConfigureTrackSource(Track& track) {
    if (track.sound == nullptr || !track.sound->Valid()) return false;
    AudioSpec source = track.sound->Spec();
    source.format = SampleFormat::S16;
    source.sample_rate = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(source.sample_rate) *
         static_cast<std::uint64_t>(track.frequency_ratio)) /
        static_cast<std::uint64_t>(math::Q15_ONE));
    if (source.sample_rate < 4000) source.sample_rate = 4000;
    track.resampler_ready = track.resampler.Configure(
        source, m_output, ResampleQuality::Linear);
    return track.resampler_ready;
}

bool Mixer::SetTrackSound(int track, const Sound* sound) {
    if (!ValidTrack(track)) return false;
    Track& value = m_tracks[track];
    if (sound != nullptr && !sound->Valid()) return false;
    StopNow(value);
    value.sound = sound;
    value.source_cursor = 0;
    value.resampler_ready = false;
    value.finished_called = false;
    if (sound != nullptr) {
        if (!ConfigureTrackSource(value)) {
            value.sound = nullptr;
            return false;
        }
    }
    return true;
}

const Sound* Mixer::TrackSound(int track) const {
    if (!ValidTrack(track)) return nullptr;
    return m_tracks[track].sound;
}

bool Mixer::PlayTrack(int track, int loops, std::uint32_t fade_in_ms) {
    if (!ValidTrack(track)) return false;
    Track& value = m_tracks[track];
    if (value.sound == nullptr || !value.sound->Valid()) return false;
    if (!ConfigureTrackSource(value)) return false;
    value.state = TrackState::Playing;
    value.source_cursor = 0;
    value.distance_gain = math::Q15_ONE;
    value.loops = loops < 0 ? -1 : loops;
    value.fade_in_total = 0;
    value.fade_in_position = 0;
    value.fade_out_total = 0;
    value.fade_out_position = 0;
    value.finished_called = false;
    value.gain = ClampGain(static_cast<std::int32_t>(
        (static_cast<std::int64_t>(value.volume) * math::Q15_ONE) /
        MIX_MAX_VOLUME));
    if (fade_in_ms != 0) {
        const std::uint32_t frames =
            MsToFrames(m_output, fade_in_ms);
        value.fade_in_total = frames == 0 ? 1 : frames;
    }
    value.resampler.Reset();
    if (value.use_3d) {
        SetTrack3DPosition(track, &value.position);
    } else if (!value.stereo_override) {
        value.pan_left = math::Q15_ONE;
        value.pan_right = math::Q15_ONE;
    }
    return true;
}

bool Mixer::StopTrack(int track, std::uint32_t fade_out_ms) {
    if (!ValidTrack(track)) return false;
    Track& value = m_tracks[track];
    if (value.state == TrackState::Stopped) return true;
    if (fade_out_ms == 0) {
        StopNow(value);
        return true;
    }
    value.state = TrackState::Stopping;
    value.fade_out_total = MsToFrames(m_output, fade_out_ms);
    if (value.fade_out_total == 0) value.fade_out_total = 1;
    value.fade_out_position = 0;
    return true;
}

bool Mixer::PauseTrack(int track) {
    if (!ValidTrack(track)) return false;
    Track& value = m_tracks[track];
    if (value.state == TrackState::Playing || value.state == TrackState::Stopping) {
        value.state = TrackState::Paused;
        return true;
    }
    return false;
}

bool Mixer::ResumeTrack(int track) {
    if (!ValidTrack(track)) return false;
    Track& value = m_tracks[track];
    if (value.state == TrackState::Paused) {
        value.state = TrackState::Playing;
        return true;
    }
    return false;
}

bool Mixer::TrackPlaying(int track) const {
    if (!ValidTrack(track)) return false;
    const TrackState state = m_tracks[track].state;
    return state == TrackState::Playing || state == TrackState::Stopping;
}

bool Mixer::TrackPaused(int track) const {
    return ValidTrack(track) && m_tracks[track].state == TrackState::Paused;
}

void Mixer::SetTrackVolume(int track, std::uint32_t volume) {
    if (!ValidTrack(track)) return;
    if (volume > MIX_MAX_VOLUME) volume = MIX_MAX_VOLUME;
    Track& value = m_tracks[track];
    value.volume = static_cast<std::int32_t>(volume);
    value.gain = ClampGain(static_cast<std::int32_t>(
        (static_cast<std::int64_t>(volume) * math::Q15_ONE) / MIX_MAX_VOLUME));
}

std::uint32_t Mixer::TrackVolume(int track) const {
    if (!ValidTrack(track)) return 0;
    return static_cast<std::uint32_t>(m_tracks[track].volume);
}

void Mixer::SetTrackGain(int track, std::int32_t gain_q15) {
    if (!ValidTrack(track)) return;
    m_tracks[track].gain = ClampGain(gain_q15);
}

std::int32_t Mixer::TrackGain(int track) const {
    if (!ValidTrack(track)) return 0;
    return m_tracks[track].gain;
}

void Mixer::SetTrackPan(int track, std::int32_t pan_q15) {
    if (!ValidTrack(track)) return;
    Track& value = m_tracks[track];
    value.stereo_override = false;
    value.use_3d = false;
    value.distance_gain = math::Q15_ONE;
    math::PanGains(pan_q15, value.pan_left, value.pan_right);
}

void Mixer::SetTrackStereo(int track, const StereoGains* gains) {
    if (!ValidTrack(track)) return;
    Track& value = m_tracks[track];
    if (gains == nullptr) {
        value.stereo_override = false;
        value.pan_left = value.pan_right = math::Q15_ONE;
        value.distance_gain = math::Q15_ONE;
        return;
    }
    value.stereo = *gains;
    value.stereo_override = true;
    value.use_3d = false;
    value.distance_gain = math::Q15_ONE;
    value.pan_left = ClampGain(gains->left);
    value.pan_right = ClampGain(gains->right);
}

void Mixer::SetTrack3DPosition(int track, const Point3D* position) {
    if (!ValidTrack(track)) return;
    Track& value = m_tracks[track];
    if (position == nullptr) {
        value.use_3d = false;
        return;
    }
    value.position = *position;
    value.use_3d = true;
    value.stereo_override = false;
    const std::int32_t dx = position->x - m_listener.x;
    const std::int32_t dy = position->y - m_listener.y;
    const std::int32_t dz = position->z - m_listener.z;
    const std::int64_t squared =
        static_cast<std::int64_t>(dx) * dx +
        static_cast<std::int64_t>(dy) * dy +
        static_cast<std::int64_t>(dz) * dz;
    const std::uint32_t clamped = static_cast<std::uint32_t>(
        squared > 0xFFFF'FFFFll ? 0xFFFF'FFFFll : squared);
    const std::int32_t distance = static_cast<std::int32_t>(math::SqrtU32(clamped));
    const std::int32_t pan = static_cast<std::int32_t>(
        (static_cast<std::int64_t>(dx) * math::Q15_ONE) /
        (static_cast<std::int64_t>(distance) + 1000));
    math::PanGains(pan, value.pan_left, value.pan_right);
    value.distance_gain = math::DistanceGainQ15(distance);
}

void Mixer::SetTrackFrequencyRatio(int track, std::int32_t ratio_q15) {
    if (!ValidTrack(track)) return;
    Track& value = m_tracks[track];
    value.frequency_ratio = ratio_q15 < 16384 ? 16384
                          : (ratio_q15 > 65536 ? 65536 : ratio_q15);
    if (value.sound != nullptr) {
        (void)ConfigureTrackSource(value);
        value.resampler.Reset();
    }
}

void Mixer::SetTrackLoops(int track, int loops) {
    if (ValidTrack(track)) m_tracks[track].loops = loops < 0 ? -1 : loops;
}

std::uint32_t Mixer::TrackPosition(int track) const {
    if (!ValidTrack(track)) return 0;
    return m_tracks[track].source_cursor;
}

bool Mixer::SetTrackPosition(int track, std::uint32_t frame) {
    if (!ValidTrack(track)) return false;
    Track& value = m_tracks[track];
    if (value.sound == nullptr || frame >= value.sound->Frames()) return false;
    value.source_cursor = frame;
    value.resampler.Reset();
    return true;
}

std::uint32_t Mixer::TrackRemaining(int track) const {
    if (!ValidTrack(track)) return 0;
    const Track& value = m_tracks[track];
    if (value.sound == nullptr) return 0;
    if (value.source_cursor >= value.sound->Frames()) return 0;
    return value.sound->Frames() - value.source_cursor;
}

void Mixer::SetTrackStoppedCallback(int track, TrackStoppedCallback callback,
                                    void* user) {
    if (!ValidTrack(track)) return;
    m_tracks[track].stopped = callback;
    m_tracks[track].stopped_user = user;
}

void Mixer::SetTrackPostMix(int track, MixCallback callback, void* user) {
    if (!ValidTrack(track)) return;
    m_tracks[track].post = callback;
    m_tracks[track].post_user = user;
}

bool Mixer::AddTrackEffect(int track, const Effect& effect) {
    if (!ValidTrack(track) || !effect.Valid()) return false;
    Track& value = m_tracks[track];
    if (value.effect_count >= MAX_TRACK_EFFECTS) return false;
    value.effects[value.effect_count++] = effect;
    return true;
}

void Mixer::ClearTrackEffects(int track) {
    if (ValidTrack(track)) m_tracks[track].effect_count = 0;
}

int Mixer::TrackGroup(int track) const {
    if (!ValidTrack(track)) return -1;
    return m_tracks[track].group;
}

bool Mixer::SetTrackGroup(int track, int group) {
    if (!ValidTrack(track)) return false;
    if (group >= 0 && !ValidGroup(group)) return false;
    m_tracks[track].group = group;
    return true;
}

int Mixer::CreateGroup() {
    for (std::size_t index = 0; index < MAX_MIX_GROUPS; ++index) {
        if (!m_groups[index].active) {
            m_groups[index] = Group{};
            m_groups[index].active = true;
            return static_cast<int>(index);
        }
    }
    return -1;
}

bool Mixer::DestroyGroup(int group) {
    if (!ValidGroup(group)) return false;
    m_groups[group].active = false;
    for (std::size_t index = 0; index < m_track_count; ++index) {
        if (m_tracks[index].group == group) m_tracks[index].group = -1;
    }
    return true;
}

void Mixer::SetGroupGain(int group, std::int32_t gain_q15) {
    if (ValidGroup(group)) m_groups[group].gain = ClampGain(gain_q15);
}

std::int32_t Mixer::GroupGain(int group) const {
    return ValidGroup(group) ? m_groups[group].gain : 0;
}

bool Mixer::AddGroupEffect(int group, const Effect& effect) {
    if (!ValidGroup(group) || !effect.Valid()) return false;
    Group& value = m_groups[group];
    if (value.effect_count >= MAX_TRACK_EFFECTS) return false;
    value.effects[value.effect_count++] = effect;
    return true;
}

void Mixer::ClearGroupEffects(int group) {
    if (ValidGroup(group)) m_groups[group].effect_count = 0;
}

void Mixer::SetGroupPostMix(int group, MixCallback callback, void* user) {
    if (!ValidGroup(group)) return;
    m_groups[group].post = callback;
    m_groups[group].post_user = user;
}

void Mixer::SetMasterGain(std::int32_t gain_q15) {
    m_master_gain = ClampGain(gain_q15);
}

void Mixer::SetPostMix(MixCallback callback, void* user) {
    m_post = callback;
    m_post_user = user;
}

bool Mixer::OpenDevice() {
    aura::kernel::sys::AudioInfo info{};
    if (!aura::kernel::sys::Audio(info).IsOk() || info.ready == 0) {
        m_device_ready = false;
        return false;
    }
    if (info.sample_rate != m_output.sample_rate ||
        info.channels != m_output.channels || info.bits != 16) {
        m_device_ready = false;
        return false;
    }
    m_device_ready = true;
    return true;
}

void Mixer::CloseDevice() {
    if (m_device_ready) {
        (void)aura::kernel::sys::AudioStop();
        m_device_ready = false;
    }
}

bool Mixer::Pump(std::uint32_t frames) {
    if (!m_device_ready || frames == 0 || frames > PUMP_MAX_FRAMES ||
        !EnsureScratch(frames)) {
        return false;
    }
    Render(m_pump_scratch, frames);
    if (!aura::kernel::sys::AudioPlay(m_pump_scratch,
                                      static_cast<std::uint32_t>(frames)).IsOk()) {
        m_device_ready = false;
        return false;
    }
    return true;
}

void Mixer::StopNow(Track& track) {
    if (track.state != TrackState::Stopped) {
        track.state = TrackState::Stopped;
        NotifyStopped(track);
    }
}

void Mixer::NotifyStopped(Track& track) {
    if (track.finished_called) return;
    track.finished_called = true;
    if (track.stopped != nullptr) {
        const int index = static_cast<int>(&track - m_tracks);
        track.stopped(track.stopped_user, index);
    }
}

void Mixer::RenderTrack(Track& track, std::uint32_t frames) {
    const std::uint8_t channels = m_output.channels;
    const std::size_t samples = static_cast<std::size_t>(frames) * channels;
    memset(m_track_scratch, 0, samples * sizeof(std::int16_t));
    if (track.sound == nullptr || !track.resampler_ready ||
        track.state == TrackState::Stopped || track.state == TrackState::Paused) {
        return;
    }

    std::uint32_t written = 0;
    bool end_of_stream = false;
    std::uint32_t guard = 0;
    while (written < frames && guard++ < 64) {
        const std::uint32_t sound_frames = track.sound->Frames();
        if (track.source_cursor >= sound_frames) {
            if (track.loops != 0) {
                track.source_cursor = 0;
                if (track.loops > 0) --track.loops;
            } else {
                end_of_stream = true;
                break;
            }
        }
        const std::uint32_t available = sound_frames - track.source_cursor;
        const std::uint32_t chunk = available < frames ? available : frames;
        if (chunk == 0) {
            end_of_stream = true;
            break;
        }
        const std::uint32_t source_samples = chunk * track.sound->Spec().channels;
        memcpy(m_source_scratch,
               track.sound->Samples() +
                   static_cast<std::size_t>(track.source_cursor) *
                       track.sound->Spec().channels,
               source_samples * sizeof(std::int16_t));
        const std::uint32_t produced = track.resampler.Process(
            m_source_scratch, chunk, m_track_scratch + written * channels,
            frames - written, false);
        track.source_cursor += chunk;
        written += produced;
        if (produced == 0 && chunk == 0) break;
        if (track.source_cursor >= sound_frames && track.loops == 0) {
            end_of_stream = true;
            break;
        }
    }
    if (end_of_stream && written < frames) {
        const std::uint32_t produced = track.resampler.Process(
            nullptr, 0, m_track_scratch + written * channels, frames - written, true);
        written += produced;
    }

    // Enveloppe de fondu, appliquée avant le gain de piste.
    bool stop_after = false;
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        std::int32_t fade = math::Q15_ONE;
        if (track.fade_in_total != 0) {
            if (track.fade_in_position < track.fade_in_total) {
                fade = static_cast<std::int32_t>(
                    (static_cast<std::uint64_t>(math::Q15_ONE) *
                     track.fade_in_position) / track.fade_in_total);
                ++track.fade_in_position;
            } else {
                track.fade_in_total = 0;
            }
        }
        if (track.state == TrackState::Stopping) {
            if (track.fade_out_total == 0) {
                stop_after = true;
            } else if (track.fade_out_position < track.fade_out_total) {
                const std::int32_t out = static_cast<std::int32_t>(
                    (static_cast<std::uint64_t>(math::Q15_ONE) *
                     (track.fade_out_total - track.fade_out_position)) /
                    track.fade_out_total);
                fade = Scale(fade, out);
                ++track.fade_out_position;
            } else {
                stop_after = true;
            }
        }
        for (std::uint8_t channel = 0; channel < channels; ++channel) {
            m_track_scratch[static_cast<std::size_t>(frame) * channels + channel] =
                static_cast<std::int16_t>(Scale(
                    m_track_scratch[static_cast<std::size_t>(frame) * channels + channel],
                    fade));
        }
    }

    for (std::uint32_t index = 0; index < track.effect_count; ++index) {
        if (track.effects[index].enabled && track.effects[index].Valid()) {
            track.effects[index].process(track.effects[index].user, m_track_scratch,
                                         frames, channels, m_output.sample_rate);
        }
    }
    if (track.post != nullptr) {
        track.post(track.post_user, m_output, m_track_scratch, frames);
    }
    if (stop_after || (end_of_stream && track.loops == 0)) {
        track.state = TrackState::Stopped;
        NotifyStopped(track);
    }
}

void Mixer::Render(std::int16_t* output, std::uint32_t frames) {
    if (output == nullptr || frames == 0 || !EnsureScratch(frames)) return;
    const std::uint8_t channels = m_output.channels;
    const std::size_t samples = static_cast<std::size_t>(frames) * channels;
    memset(m_master_scratch, 0, samples * sizeof(std::int32_t));

    for (std::size_t group_index = 0; group_index < MAX_MIX_GROUPS; ++group_index) {
        Group& group = m_groups[group_index];
        if (!group.active) continue;
        memset(m_group_scratch, 0, samples * sizeof(std::int32_t));
        for (std::size_t track_index = 0; track_index < m_track_count; ++track_index) {
            Track& track = m_tracks[track_index];
            if (track.group != static_cast<int>(group_index)) continue;
            RenderTrack(track, frames);
            for (std::uint32_t frame = 0; frame < frames; ++frame) {
                for (std::uint8_t channel = 0; channel < channels; ++channel) {
                    const std::size_t index =
                        static_cast<std::size_t>(frame) * channels + channel;
                    const std::int32_t pan =
                        channels == 1
                            ? (track.pan_left + track.pan_right) / 2
                            : (channel == 0 ? track.pan_left : track.pan_right);
                    const std::int32_t effective =
                        Scale(Scale(track.gain, pan), track.distance_gain);
                    m_group_scratch[index] += Scale(m_track_scratch[index], effective);
                }
            }
        }
        for (std::size_t index = 0; index < samples; ++index) {
            m_effect_scratch[index] = static_cast<std::int16_t>(
                Clamp15(m_group_scratch[index]));
        }
        for (std::uint32_t index = 0; index < group.effect_count; ++index) {
            if (group.effects[index].enabled && group.effects[index].Valid()) {
                group.effects[index].process(group.effects[index].user,
                                             m_effect_scratch, frames, channels,
                                             m_output.sample_rate);
            }
        }
        if (group.post != nullptr) {
            group.post(group.post_user, m_output, m_effect_scratch, frames);
        }
        for (std::size_t index = 0; index < samples; ++index) {
            m_master_scratch[index] += Scale(m_effect_scratch[index], group.gain);
        }
    }

    for (std::size_t track_index = 0; track_index < m_track_count; ++track_index) {
        Track& track = m_tracks[track_index];
        if (track.group >= 0) continue;
        RenderTrack(track, frames);
        for (std::uint32_t frame = 0; frame < frames; ++frame) {
            for (std::uint8_t channel = 0; channel < channels; ++channel) {
                const std::size_t index =
                    static_cast<std::size_t>(frame) * channels + channel;
                const std::int32_t pan =
                    channels == 1
                        ? (track.pan_left + track.pan_right) / 2
                        : (channel == 0 ? track.pan_left : track.pan_right);
                const std::int32_t effective =
                    Scale(Scale(track.gain, pan), track.distance_gain);
                m_master_scratch[index] += Scale(m_track_scratch[index], effective);
            }
        }
    }

    for (std::size_t index = 0; index < samples; ++index) {
        m_effect_scratch[index] = static_cast<std::int16_t>(
            Clamp15(Scale(m_master_scratch[index], m_master_gain)));
    }
    if (m_post != nullptr) {
        m_post(m_post_user, m_output, m_effect_scratch, frames);
    }
    for (std::size_t index = 0; index < samples; ++index) {
        output[index] = m_effect_scratch[index];
    }
}

// ----------------------------------------------------------------------
// API canaux
// ----------------------------------------------------------------------

int Mixer::PlayChannel(int channel, const Sound& sound, int loops,
                       std::uint32_t fade_in_ms) {
    int selected = -1;
    if (channel >= 0 && static_cast<std::uint32_t>(channel) < m_track_count) {
        selected = channel;
    } else if (channel < 0) {
        for (std::uint32_t offset = 0; offset < m_track_count; ++offset) {
            const std::uint32_t index =
                (static_cast<std::uint32_t>(m_next_channel) + offset) % m_track_count;
            if (!TrackPlaying(static_cast<int>(index)) &&
                !TrackPaused(static_cast<int>(index))) {
                selected = static_cast<int>(index);
                break;
            }
        }
        if (selected < 0 && m_track_count != 0) {
            selected = m_next_channel % static_cast<int>(m_track_count);
        }
    }
    if (selected < 0) return -1;
    if (!SetTrackSound(selected, &sound)) return -1;
    if (!PlayTrack(selected, loops, fade_in_ms)) return -1;
    m_next_channel = (selected + 1) % static_cast<int>(m_track_count);
    return selected;
}

bool Mixer::HaltChannel(int channel, std::uint32_t fade_out_ms) {
    return StopTrack(channel, fade_out_ms);
}

bool Mixer::FadeInChannel(int channel, const Sound& sound, int loops,
                          std::uint32_t fade_ms) {
    return PlayChannel(channel, sound, loops, fade_ms) >= 0;
}

bool Mixer::FadeOutChannel(int channel, std::uint32_t fade_ms) {
    return StopTrack(channel, fade_ms);
}

bool Mixer::PauseChannel(int channel) {
    return PauseTrack(channel);
}

bool Mixer::ResumeChannel(int channel) {
    return ResumeTrack(channel);
}

bool Mixer::ChannelPlaying(int channel) const {
    return TrackPlaying(channel);
}

void Mixer::SetChannelVolume(int channel, std::uint32_t volume) {
    SetTrackVolume(channel, volume);
}

std::uint32_t Mixer::ChannelVolume(int channel) const {
    return TrackVolume(channel);
}

void Mixer::SetChannelPanning(int channel, std::uint8_t left, std::uint8_t right) {
    if (!ValidTrack(channel)) return;
    StereoGains gains{};
    gains.left = static_cast<std::int32_t>(
        (static_cast<std::uint64_t>(left) * math::Q15_ONE) / 255);
    gains.right = static_cast<std::int32_t>(
        (static_cast<std::uint64_t>(right) * math::Q15_ONE) / 255);
    SetTrackStereo(channel, &gains);
}

void Mixer::SetChannelDistance(int channel, std::uint8_t distance) {
    if (!ValidTrack(channel)) return;
    m_tracks[channel].distance_gain = static_cast<std::int32_t>(
        (static_cast<std::uint64_t>(255 - distance) * math::Q15_ONE) / 255);
}

void Mixer::SetChannelFinished(int channel, TrackStoppedCallback callback,
                               void* user) {
    SetTrackStoppedCallback(channel, callback, user);
}

} // namespace aura::audio
