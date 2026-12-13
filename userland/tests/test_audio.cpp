/**
 * @file test_audio.cpp
 * @brief Tests de la bibliothèque audio userland.
 */

#include "audio/effects.hpp"
#include "audio/format.hpp"
#include "audio/math.hpp"
#include "audio/mixer.hpp"
#include "audio/resampler.hpp"
#include "audio/sound.hpp"
#include "audio/stream.hpp"
#include "test/framework.hpp"

namespace {

    void Write16(std::uint8_t* data, std::uint16_t value) {
        data[0] = static_cast<std::uint8_t>(value & 0xFFu);
        data[1] = static_cast<std::uint8_t>(value >> 8);
    }

    void Write32(std::uint8_t* data, std::uint32_t value) {
        data[0] = static_cast<std::uint8_t>(value & 0xFFu);
        data[1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
        data[2] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
        data[3] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
    }

    std::size_t MakeWav(std::uint8_t* output, std::uint32_t rate,
                        std::uint16_t channels, std::uint16_t bits,
                        std::uint32_t frames) {
        const std::uint16_t block = static_cast<std::uint16_t>(channels * (bits / 8));
        const std::uint32_t data_bytes = frames * block;
        Write32(output, 0x46464952);
        Write32(output + 4, 36 + data_bytes);
        Write32(output + 8, 0x45564157);
        Write32(output + 12, 0x20746D66);
        Write32(output + 16, 16);
        Write16(output + 20, 1);
        Write16(output + 22, channels);
        Write32(output + 24, rate);
        Write32(output + 28, rate * block);
        Write16(output + 32, block);
        Write16(output + 34, bits);
        Write32(output + 36, 0x61746164);
        Write32(output + 40, data_bytes);
        return 44 + data_bytes;
    }

} /* namespace */

REGISTER_TEST(audio, mathematiques, aura::kernel::test::Phase::Userland, 900) {
    namespace math = aura::audio::math;
    KTEST_EXPECT_EQ(math::Clamp(50000, -32768, 32767), 32767);
    KTEST_EXPECT_EQ(math::Saturate16(50000), std::int16_t{32767});
    KTEST_EXPECT_EQ(math::Saturate16(-50000), std::int16_t{-32768});
    KTEST_EXPECT_EQ(math::MulQ15(16384, 16384), 8192);
    KTEST_EXPECT_EQ(math::SqrtQ15(8192), 16384);
    KTEST_EXPECT_EQ(math::Log10Q15(math::Q15_ONE), 0);
    KTEST_EXPECT_EQ(math::FmodQ15(1000, 300), 100);
    KTEST_EXPECT_GE(math::HypotQ15(math::Q15_ONE / 2, math::Q15_ONE / 2), 22000);
    KTEST_EXPECT_GE(math::SinQ15(math::HALF_PI_Q15), 32760);
    KTEST_EXPECT_LE(math::SinQ15(-math::HALF_PI_Q15), -32760);
    KTEST_EXPECT_GE(math::CosQ15(0), 32760);
    const auto quarter = math::Atan2Q15(math::Q15_ONE, math::Q15_ONE);
    KTEST_EXPECT_GE(quarter, math::HALF_PI_Q15 / 2 - 200);
    KTEST_EXPECT_LE(quarter, math::HALF_PI_Q15 / 2 + 200);
    const auto a4 = math::NoteMilliHz(69);
    KTEST_EXPECT_GE(a4, 439000);
    KTEST_EXPECT_LE(a4, 441000);
    const auto octave = math::NoteMilliHz(81);
    KTEST_EXPECT_GE(octave, 879000);
    KTEST_EXPECT_LE(octave, 881000);
    const auto half = math::DbToGainQ15(-60);
    KTEST_EXPECT_GE(half, 16200);
    KTEST_EXPECT_LE(half, 16600);
    math::Q15 left = 0;
    math::Q15 right = 0;
    math::PanGains(-math::Q15_ONE, left, right);
    KTEST_EXPECT_GT(left, 32000);
    KTEST_EXPECT_LT(right, 500);
    KTEST_EXPECT_GE(math::DistanceGainQ15(1000), 16200);
    KTEST_EXPECT_LE(math::DistanceGainQ15(1000), 16600);
    math::Oscillator oscillator;
    oscillator.SetFrequency(480, 48000);
    KTEST_EXPECT_EQ(oscillator.Next(math::Waveform::Sine), std::int16_t{0});

    math::Adsr envelope;
    envelope.Configure(1, 1, 16384, 1, 1000);
    envelope.NoteOn();
    KTEST_EXPECT_TRUE(envelope.Active());
    (void)envelope.Next();
    KTEST_EXPECT_TRUE(envelope.Active());
    (void)envelope.Next();
    (void)envelope.Next();
    envelope.NoteOff();
    while (envelope.Active()) (void)envelope.Next();
    KTEST_EXPECT_FALSE(envelope.Active());
}

REGISTER_TEST(audio, formats_et_conversions, aura::kernel::test::Phase::Userland, 901) {
    using namespace aura::audio;
    KTEST_EXPECT_EQ(BytesPerFrame(AudioSpec{SampleFormat::S16, 48000, 2}), 4u);
    KTEST_EXPECT_EQ(MsToFrames(AudioSpec{SampleFormat::S16, 48000, 2}, 1000), 48000u);
    KTEST_EXPECT_EQ(FramesToMs(AudioSpec{SampleFormat::S16, 48000, 2}, 24000), 500u);

    const std::int16_t stereo[4] = {1000, -1000, 32767, -32768};
    std::uint8_t u8[4]{};
    std::int16_t back[4]{};
    Convert(stereo, AudioSpec{SampleFormat::S16, 48000, 2}, u8,
            AudioSpec{SampleFormat::U8, 48000, 2}, 2);
    Convert(u8, AudioSpec{SampleFormat::U8, 48000, 2}, back,
            AudioSpec{SampleFormat::S16, 48000, 2}, 2);
    KTEST_EXPECT_GE(back[0], 700);
    KTEST_EXPECT_LE(back[0], 1300);
    KTEST_EXPECT_GE(back[1], -1100);
    KTEST_EXPECT_LE(back[1], -900);

    const std::int16_t mono[2] = {1234, -2345};
    std::int16_t widened[4]{};
    ConvertChannels(mono, 1, widened, 2, 2);
    KTEST_EXPECT_EQ(widened[0], std::int16_t{1234});
    KTEST_EXPECT_EQ(widened[1], std::int16_t{1234});
    KTEST_EXPECT_EQ(widened[2], std::int16_t{-2345});
    KTEST_EXPECT_EQ(widened[3], std::int16_t{-2345});

    std::int16_t narrowed[2]{};
    ConvertChannels(stereo, 2, narrowed, 1, 2);
    KTEST_EXPECT_EQ(narrowed[0], std::int16_t{0});
    KTEST_EXPECT_EQ(narrowed[1], std::int16_t{0});

    const float floats[2] = {0.5f, -0.25f};
    std::int16_t decoded[2]{};
    Convert(floats, AudioSpec{SampleFormat::F32, 48000, 2}, decoded,
            AudioSpec{SampleFormat::S16, 48000, 2}, 1);
    KTEST_EXPECT_GE(decoded[0], 16000);
    KTEST_EXPECT_LE(decoded[0], 16600);
    KTEST_EXPECT_GE(decoded[1], -8400);
    KTEST_EXPECT_LE(decoded[1], -7800);

    std::int16_t source[4] = {100, 200, 300, 400};
    std::int32_t wide[4]{};
    ConvertFormat(source, SampleFormat::S16, wide, SampleFormat::S32, 2, 2);
    std::int16_t roundtrip[4]{};
    ConvertFormat(wide, SampleFormat::S32, roundtrip, SampleFormat::S16, 2, 2);
    KTEST_EXPECT_EQ(roundtrip[0], std::int16_t{100});
    KTEST_EXPECT_EQ(roundtrip[3], std::int16_t{400});
}

REGISTER_TEST(audio, reechantillonnage, aura::kernel::test::Phase::Userland, 902) {
    using namespace aura::audio;
    const AudioSpec source{SampleFormat::S16, 48000, 2};
    const AudioSpec destination{SampleFormat::S16, 24000, 2};
    Resampler down;
    KTEST_ASSERT_TRUE(down.Configure(source, destination, ResampleQuality::Linear));
    std::int16_t input[200 * 2];
    for (std::size_t index = 0; index < 200 * 2; ++index) input[index] = 1000;
    std::int16_t output[200 * 2]{};
    const std::uint32_t produced = down.Process(input, 200, output, 100);
    KTEST_EXPECT_GT(produced, 80u);
    KTEST_EXPECT_LE(produced, 100u);
    for (std::uint32_t index = 10; index < produced; ++index) {
        KTEST_EXPECT_GE(output[index * 2], 950);
        KTEST_EXPECT_LE(output[index * 2], 1050);
    }

    Resampler up;
    KTEST_ASSERT_TRUE(up.Configure(destination, source, ResampleQuality::Sinc));
    std::int16_t mono_input[100 * 2]{};
    for (std::size_t index = 0; index < 100 * 2; ++index) mono_input[index] = 500;
    std::int16_t up_output[400 * 2]{};
    const std::uint32_t up_produced = up.Process(mono_input, 100, up_output, 200);
    KTEST_EXPECT_GT(up_produced, 150u);
    KTEST_EXPECT_LE(up_produced, 200u);
    for (std::uint32_t index = 20; index < up_produced; ++index) {
        KTEST_EXPECT_GE(up_output[index * 2], 300);
        KTEST_EXPECT_LE(up_output[index * 2], 700);
    }
}

REGISTER_TEST(audio, flux_et_sons, aura::kernel::test::Phase::Userland, 903) {
    using namespace aura::audio;
    AudioStream stream;
    const AudioSpec source{SampleFormat::S16, 48000, 2};
    const AudioSpec destination{SampleFormat::S16, 24000, 2};
    KTEST_ASSERT_TRUE(stream.Configure(source, destination));
    std::int16_t frames[64 * 2]{};
    for (std::size_t index = 0; index < 64 * 2; ++index) frames[index] = 1234;
    KTEST_ASSERT_TRUE(stream.Put(frames, sizeof(frames)));
    stream.Flush();
    KTEST_EXPECT_GT(stream.Available(), 0u);
    std::int16_t output[64 * 2]{};
    const std::uint32_t got = stream.Get(output, 32);
    KTEST_EXPECT_EQ(got, 32u);
    stream.Clear();
    KTEST_EXPECT_EQ(stream.Available(), 0u);

    std::uint8_t wav[64]{};
    const std::size_t size = MakeWav(wav, 44100, 1, 16, 2);
    Write16(wav + 44, 1000);
    Write16(wav + 46, 30000);
    Sound* sound = Sound::LoadWav(wav, size);
    KTEST_ASSERT_TRUE(sound != nullptr);
    KTEST_EXPECT_EQ(sound->Spec().sample_rate, 44100u);
    KTEST_EXPECT_EQ(sound->Spec().channels, std::uint8_t{1});
    KTEST_EXPECT_EQ(sound->Frames(), 2u);
    KTEST_EXPECT_EQ(sound->Samples()[1], std::int16_t{30000});
    delete sound;

    Sound* tone = Sound::CreateSineWave(1000, 10000, 10);
    KTEST_ASSERT_TRUE(tone != nullptr);
    KTEST_EXPECT_EQ(tone->Frames(), 480u);
    KTEST_EXPECT_NE(tone->Samples()[100], std::int16_t{0});
    KTEST_EXPECT_EQ(tone->Samples()[0], std::int16_t{0});
    delete tone;
}

REGISTER_TEST(audio, mixeur_pistes_et_effets,
              aura::kernel::test::Phase::Userland, 904) {
    using namespace aura::audio;
    Sound* tone = Sound::CreateSineWave(440, 12000, 50);
    KTEST_ASSERT_TRUE(tone != nullptr);

    AudioSpec output{};
    output.format = SampleFormat::S16;
    output.sample_rate = 48000;
    output.channels = 2;
    Mixer mixer;
    KTEST_ASSERT_TRUE(mixer.Configure(output, 8));
    KTEST_ASSERT_EQ(mixer.PlayChannel(-1, *tone, 0, 0), 0);
    KTEST_EXPECT_TRUE(mixer.ChannelPlaying(0));
    mixer.SetChannelVolume(0, 96);
    KTEST_EXPECT_EQ(mixer.ChannelVolume(0), 96u);

    std::int16_t block[256 * 2]{};
    mixer.Render(block, 256);
    bool non_zero = false;
    for (std::size_t index = 0; index < 256 * 2; ++index) {
        if (block[index] != 0) non_zero = true;
        KTEST_EXPECT_GE(block[index], std::int16_t{-32768});
        KTEST_EXPECT_LE(block[index], std::int16_t{32767});
    }
    KTEST_EXPECT_TRUE(non_zero);

    // Un groupe muet doit couper la piste.
    const int group = mixer.CreateGroup();
    KTEST_ASSERT_GE(group, 0);
    KTEST_EXPECT_TRUE(mixer.SetTrackGroup(0, group));
    mixer.SetGroupGain(group, 0);
    std::int16_t muted[128 * 2]{};
    mixer.Render(muted, 128);
    for (std::size_t index = 0; index < 128 * 2; ++index) {
        KTEST_EXPECT_EQ(muted[index], std::int16_t{0});
    }
    mixer.SetGroupGain(group, math::Q15_ONE);

    // Effet de saturation : la sortie doit rester finie et non silencieuse.
    Distortion distortion;
    distortion.Configure(2 * math::Q15_ONE, math::Q15_ONE);
    KTEST_EXPECT_TRUE(mixer.AddTrackEffect(0, distortion.MakeEffect()));
    std::int16_t effected[128 * 2]{};
    mixer.Render(effected, 128);
    non_zero = false;
    for (std::size_t index = 0; index < 128 * 2; ++index) {
        if (effected[index] != 0) non_zero = true;
    }
    KTEST_EXPECT_TRUE(non_zero);

    // Fondu de sortie : la piste finit par s'arrêter et le callback est appelé.
    static int stopped = 0;
    stopped = 0;
    mixer.SetTrackStoppedCallback(0, [](void*, int) { ++stopped; });
    (void)mixer.HaltChannel(0, 5);
    for (int iteration = 0; iteration < 40; ++iteration) {
        std::int16_t tail[64 * 2]{};
        mixer.Render(tail, 64);
        if (!mixer.TrackPlaying(0)) break;
    }
    KTEST_EXPECT_FALSE(mixer.TrackPlaying(0));
    KTEST_EXPECT_EQ(stopped, 1);

    // Fin naturelle : une piste non bouclée doit s'arrêter et notifier.
    stopped = 0;
    KTEST_ASSERT_TRUE(mixer.PlayTrack(0, 0, 0));
    for (int iteration = 0; iteration < 100 && mixer.TrackPlaying(0); ++iteration) {
        std::int16_t tail[64 * 2]{};
        mixer.Render(tail, 64);
    }
    KTEST_EXPECT_FALSE(mixer.TrackPlaying(0));
    KTEST_EXPECT_EQ(stopped, 1);

    delete tone;
}

REGISTER_TEST(audio, sortie_materielle, aura::kernel::test::Phase::Userland, 905) {
    using namespace aura::audio;
    Sound* tone = Sound::CreateSineWave(880, 6000, 20);
    KTEST_ASSERT_TRUE(tone != nullptr);
    Mixer mixer;
    AudioSpec spec{};
    spec.format = SampleFormat::S16;
    spec.sample_rate = 48000;
    spec.channels = 2;
    KTEST_ASSERT_TRUE(mixer.Configure(spec, 4));
    if (mixer.OpenDevice()) {
        KTEST_ASSERT_GE(mixer.PlayChannel(0, *tone, 0, 0), 0);
        KTEST_EXPECT_TRUE(mixer.Pump(256));
        mixer.CloseDevice();
    } else {
        // Machine sans sortie audio : le mélangeur hors ligne reste valide.
        KTEST_ASSERT_GE(mixer.PlayChannel(0, *tone, 0, 0), 0);
        std::int16_t block[64 * 2]{};
        mixer.Render(block, 64);
    }
    delete tone;
}
