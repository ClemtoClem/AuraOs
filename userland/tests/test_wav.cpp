/**
 * @file test_wav.cpp
 * @brief Tests du décodeur WAV PCM.
 */

#include "media/wav.hpp"

#include "test/framework.hpp"

namespace {

    void Write16(std::uint8_t* data, std::uint16_t value) {
        data[0] = static_cast<std::uint8_t>(value & 0xFF);
        data[1] = static_cast<std::uint8_t>(value >> 8);
    }

    void Write32(std::uint8_t* data, std::uint32_t value) {
        data[0] = static_cast<std::uint8_t>(value & 0xFF);
        data[1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
        data[2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
        data[3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
    }

    std::size_t MakeWav(std::uint8_t* output, std::uint32_t rate,
                        std::uint16_t channels, std::uint16_t bits) {
        const std::uint16_t block = static_cast<std::uint16_t>(channels * (bits / 8));
        const std::size_t data_bytes = static_cast<std::size_t>(block) * 2;
        Write32(output, 0x46464952);       // RIFF
        Write32(output + 4, static_cast<std::uint32_t>(36 + data_bytes));
        Write32(output + 8, 0x45564157);   // WAVE
        Write32(output + 12, 0x20746D66);  // fmt
        Write32(output + 16, 16);
        Write16(output + 20, 1);
        Write16(output + 22, channels);
        Write32(output + 24, rate);
        Write32(output + 28, rate * block);
        Write16(output + 32, block);
        Write16(output + 34, bits);
        Write32(output + 36, 0x61746164);  // data
        Write32(output + 40, static_cast<std::uint32_t>(data_bytes));
        return 44 + data_bytes;
    }

} /* namespace */

REGISTER_TEST(wav, pcm16_mono, aura::kernel::test::Phase::Userland, 800) {
    std::uint8_t wav[64]{};
    const std::size_t size = MakeWav(wav, 48000, 1, 16);
    Write16(wav + 44, 1000);
    Write16(wav + 46, 30000);

    aura::media::WavDecoder decoder;
    KTEST_ASSERT_TRUE(decoder.Open(wav, size));
    KTEST_EXPECT_EQ(decoder.Info().sample_rate, 48000u);
    KTEST_EXPECT_EQ(decoder.Info().channels, 1u);
    KTEST_EXPECT_EQ(decoder.Info().bits, 16u);
    KTEST_EXPECT_EQ(decoder.Info().total_frames_48k, std::uint64_t{2});

    std::int16_t output[4]{};
    KTEST_EXPECT_EQ(decoder.Read(output, 2), 2u);
    KTEST_EXPECT_EQ(output[0], 1000);
    KTEST_EXPECT_EQ(output[1], 1000);
    KTEST_EXPECT_EQ(output[2], 30000);
    KTEST_EXPECT_EQ(output[3], 30000);
    KTEST_EXPECT_EQ(decoder.Read(output, 2), 0u);
}

REGISTER_TEST(wav, pcm8_stereo_et_invalides, aura::kernel::test::Phase::Userland, 801) {
    std::uint8_t wav[64]{};
    const std::size_t size = MakeWav(wav, 48000, 2, 8);
    wav[44] = 128;
    wav[45] = 255;
    wav[46] = 0;
    wav[47] = 128;

    aura::media::WavDecoder decoder;
    KTEST_ASSERT_TRUE(decoder.Open(wav, size));
    KTEST_EXPECT_EQ(decoder.Info().total_frames_48k, std::uint64_t{2});

    std::int16_t output[8]{};
    KTEST_EXPECT_EQ(decoder.Read(output, 2), 2u);
    KTEST_EXPECT_EQ(output[0], 0);
    KTEST_EXPECT_EQ(output[1], 32512);
    KTEST_EXPECT_EQ(output[2], -32768);

    aura::media::WavDecoder invalid;
    wav[0] = 0;
    KTEST_EXPECT_FALSE(invalid.Open(wav, size));
}
