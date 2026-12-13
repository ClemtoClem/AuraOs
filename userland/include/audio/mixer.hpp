#pragma once

/**
 * @file mixer.hpp
 * @brief Mélangeur multipiste, groupes, canaux et effets.
 *
 * L'API reprend les idées de SDL_mixer 3 : un mélangeur possède des pistes,
 * chaque piste référence un `Sound`, et les groupes permettent d'appliquer un
 * gain et des effets à un ensemble de pistes. Une API « canaux » compatible
 * avec l'ancien SDL_mixer est fournie par-dessus les mêmes objets.
 *
 * Toutes les opérations de rendu sont sans allocation après `Configure` ;
 * `EnsureScratch` n'agrandit les tampons que si l'appelant demande un bloc
 * plus grand que le précédent.
 *
 * Le mélangeur ne crée pas de thread : `Pump` rend un bloc et l'envoie au
 * pilote noyau. Une application l'appelle depuis sa boucle (`OnTick`) ou un
 * service audio dédié.
 */

#include <cstddef>
#include <cstdint>

#include "audio/effect.hpp"
#include "audio/format.hpp"
#include "audio/resampler.hpp"
#include "audio/sound.hpp"

namespace aura::audio {

    inline constexpr std::size_t MAX_MIX_TRACKS = 32;
    inline constexpr std::size_t MAX_MIX_GROUPS = 8;
    inline constexpr std::size_t MAX_TRACK_EFFECTS = 4;
    inline constexpr std::uint32_t MIX_MAX_VOLUME = 128;

    struct Point3D {
        std::int32_t x = 0; ///< millimètres
        std::int32_t y = 0;
        std::int32_t z = 0;
    };

    struct StereoGains {
        std::int32_t left = 32768;
        std::int32_t right = 32768;
    };

    using TrackStoppedCallback = void (*)(void* user, int track);
    using MixCallback = void (*)(void* user, const AudioSpec& spec,
                                 std::int16_t* pcm, std::uint32_t frames);

    class Mixer {
    public:
        Mixer() = default;
        ~Mixer();
        Mixer(const Mixer&) = delete;
        Mixer& operator=(const Mixer&) = delete;

        /// Nombre de pistes disponibles (0..MAX_MIX_TRACKS).
        [[nodiscard]] bool Configure(const AudioSpec& output = AudioSpec{},
                                     std::uint32_t tracks = 16);
        void Shutdown();

        [[nodiscard]] const AudioSpec& OutputSpec() const { return m_output; }
        [[nodiscard]] std::uint32_t TrackCapacity() const { return m_track_count; }

        // ------------------------------------------------------------------
        // Sortie matérielle
        // ------------------------------------------------------------------
        [[nodiscard]] bool OpenDevice();
        void CloseDevice();
        [[nodiscard]] bool DeviceReady() const { return m_device_ready; }
        /// Rend et envoie un bloc au pilote. `frames` est borné à 4096.
        [[nodiscard]] bool Pump(std::uint32_t frames = 1024);

        // ------------------------------------------------------------------
        // Réglages globaux
        // ------------------------------------------------------------------
        void SetMasterGain(std::int32_t gain_q15);
        [[nodiscard]] std::int32_t MasterGain() const { return m_master_gain; }
        void SetListener(const Point3D& position) { m_listener = position; }
        [[nodiscard]] const Point3D& Listener() const { return m_listener; }
        void SetPostMix(MixCallback callback, void* user = nullptr);

        // ------------------------------------------------------------------
        // Pistes
        // ------------------------------------------------------------------
        [[nodiscard]] bool SetTrackSound(int track, const Sound* sound);
        [[nodiscard]] const Sound* TrackSound(int track) const;
        [[nodiscard]] bool PlayTrack(int track, int loops = 0,
                                     std::uint32_t fade_in_ms = 0);
        [[nodiscard]] bool StopTrack(int track, std::uint32_t fade_out_ms = 0);
        [[nodiscard]] bool PauseTrack(int track);
        [[nodiscard]] bool ResumeTrack(int track);
        [[nodiscard]] bool TrackPlaying(int track) const;
        [[nodiscard]] bool TrackPaused(int track) const;

        void SetTrackVolume(int track, std::uint32_t volume);
        [[nodiscard]] std::uint32_t TrackVolume(int track) const;
        void SetTrackGain(int track, std::int32_t gain_q15);
        [[nodiscard]] std::int32_t TrackGain(int track) const;
        void SetTrackPan(int track, std::int32_t pan_q15);
        void SetTrackStereo(int track, const StereoGains* gains);
        void SetTrack3DPosition(int track, const Point3D* position);
        void SetTrackFrequencyRatio(int track, std::int32_t ratio_q15);
        void SetTrackLoops(int track, int loops);

        [[nodiscard]] std::uint32_t TrackPosition(int track) const;
        [[nodiscard]] bool SetTrackPosition(int track, std::uint32_t frame);
        [[nodiscard]] std::uint32_t TrackRemaining(int track) const;

        void SetTrackStoppedCallback(int track, TrackStoppedCallback callback,
                                     void* user = nullptr);
        void SetTrackPostMix(int track, MixCallback callback, void* user = nullptr);
        [[nodiscard]] bool AddTrackEffect(int track, const Effect& effect);
        void ClearTrackEffects(int track);

        [[nodiscard]] int TrackGroup(int track) const;
        [[nodiscard]] bool SetTrackGroup(int track, int group);

        // ------------------------------------------------------------------
        // Groupes
        // ------------------------------------------------------------------
        [[nodiscard]] int CreateGroup();
        [[nodiscard]] bool DestroyGroup(int group);
        void SetGroupGain(int group, std::int32_t gain_q15);
        [[nodiscard]] std::int32_t GroupGain(int group) const;
        [[nodiscard]] bool AddGroupEffect(int group, const Effect& effect);
        void ClearGroupEffects(int group);
        void SetGroupPostMix(int group, MixCallback callback, void* user = nullptr);

        // ------------------------------------------------------------------
        // API « canaux » (compatible dans l'esprit avec SDL_mixer 2)
        // ------------------------------------------------------------------
        /// `channel` -1 choisit la première piste libre.
        [[nodiscard]] int PlayChannel(int channel, const Sound& sound,
                                      int loops = 0, std::uint32_t fade_in_ms = 0);
        [[nodiscard]] bool HaltChannel(int channel, std::uint32_t fade_out_ms = 0);
        [[nodiscard]] bool FadeInChannel(int channel, const Sound& sound, int loops,
                                         std::uint32_t fade_ms);
        [[nodiscard]] bool FadeOutChannel(int channel, std::uint32_t fade_ms);
        [[nodiscard]] bool PauseChannel(int channel);
        [[nodiscard]] bool ResumeChannel(int channel);
        [[nodiscard]] bool ChannelPlaying(int channel) const;
        void SetChannelVolume(int channel, std::uint32_t volume);
        [[nodiscard]] std::uint32_t ChannelVolume(int channel) const;
        void SetChannelPanning(int channel, std::uint8_t left, std::uint8_t right);
        void SetChannelDistance(int channel, std::uint8_t distance);
        void SetChannelFinished(int channel, TrackStoppedCallback callback,
                                void* user = nullptr);

        // ------------------------------------------------------------------
        // Rendu hors ligne (tests, export, service)
        // ------------------------------------------------------------------
        void Render(std::int16_t* output, std::uint32_t frames);

    private:
        enum class TrackState : std::uint8_t { Stopped, Playing, Paused, Stopping };

        struct Track {
            const Sound* sound = nullptr;
            Resampler resampler;
            TrackState state = TrackState::Stopped;
            bool resampler_ready = false;
            int loops = 0;
            std::uint32_t source_cursor = 0;
            std::int32_t volume = MIX_MAX_VOLUME;
            std::int32_t gain = 32768;
            std::int32_t pan_left = 32768;
            std::int32_t pan_right = 32768;
            StereoGains stereo{};
            bool stereo_override = false;
            bool use_3d = false;
            Point3D position{};
            std::int32_t distance_gain = 32768;
            int group = -1;
            std::int32_t frequency_ratio = 32768;
            std::uint32_t fade_in_total = 0;
            std::uint32_t fade_in_position = 0;
            std::uint32_t fade_out_total = 0;
            std::uint32_t fade_out_position = 0;
            Effect effects[MAX_TRACK_EFFECTS]{};
            std::uint32_t effect_count = 0;
            TrackStoppedCallback stopped = nullptr;
            void* stopped_user = nullptr;
            MixCallback post = nullptr;
            void* post_user = nullptr;
            bool finished_called = false;
        };

        struct Group {
            bool active = false;
            std::int32_t gain = 32768;
            Effect effects[MAX_TRACK_EFFECTS]{};
            std::uint32_t effect_count = 0;
            MixCallback post = nullptr;
            void* post_user = nullptr;
        };

        [[nodiscard]] bool ValidTrack(int track) const;
        [[nodiscard]] bool ValidGroup(int group) const;
        [[nodiscard]] bool EnsureScratch(std::uint32_t frames);
        void ReleaseScratch();
        [[nodiscard]] bool ConfigureTrackSource(Track& track);
        void RenderTrack(Track& track, std::uint32_t frames);
        void StopNow(Track& track);
        void NotifyStopped(Track& track);

        AudioSpec m_output{SampleFormat::S16, 48'000, 2};
        std::uint32_t m_track_count = 0;
        Track m_tracks[MAX_MIX_TRACKS]{};
        Group m_groups[MAX_MIX_GROUPS]{};
        std::int32_t m_master_gain = 32768;
        Point3D m_listener{};
        MixCallback m_post = nullptr;
        void* m_post_user = nullptr;
        int m_next_channel = 0;
        bool m_device_ready = false;

        std::uint32_t m_scratch_frames = 0;
        std::int16_t* m_track_scratch = nullptr;
        std::int16_t* m_source_scratch = nullptr;
        std::int32_t* m_master_scratch = nullptr;
        std::int32_t* m_group_scratch = nullptr;
        std::int16_t* m_effect_scratch = nullptr;
        std::int16_t* m_pump_scratch = nullptr;
    };

} // namespace aura::audio
