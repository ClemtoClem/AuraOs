/**
 * @file test_media.cpp
 * @brief Decodage BMP et registre de l'application multimedia.
 */

#include "gfx/bmp.hpp"

#include "test/framework.hpp"

namespace {

    namespace gfx = aura::gfx;

    void Write16(std::uint8_t* data, std::uint16_t value) {
        data[0] = static_cast<std::uint8_t>(value & 0xFF);
        data[1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    }

    void Write32(std::uint8_t* data, std::uint32_t value) {
        data[0] = static_cast<std::uint8_t>(value & 0xFF);
        data[1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
        data[2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
        data[3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
    }

} /* namespace */

REGISTER_TEST(media, bmp_2x2, aura::kernel::test::Phase::Userland, 450) {
    std::uint8_t bmp[70]{};
    bmp[0] = 'B';
    bmp[1] = 'M';
    Write32(bmp + 2, sizeof(bmp));
    Write32(bmp + 10, 54);
    Write32(bmp + 14, 40);
    Write32(bmp + 18, 2);
    Write32(bmp + 22, 2);
    Write16(bmp + 26, 1);
    Write16(bmp + 28, 24);
    // Ligne du bas (stockee en premier) : rouge, vert.
    bmp[54] = 0;
    bmp[55] = 0;
    bmp[56] = 255;
    bmp[57] = 0;
    bmp[58] = 255;
    bmp[59] = 0;
    // Ligne du haut : bleu, blanc.
    bmp[62] = 255;
    bmp[63] = 0;
    bmp[64] = 0;
    bmp[65] = 255;
    bmp[66] = 255;
    bmp[67] = 255;

    std::uint32_t pixels[4]{};
    const gfx::Bmp::Result result =
        gfx::Bmp::Decode(bmp, sizeof(bmp), pixels, 960, 600);
    KTEST_ASSERT(result.ok);
    KTEST_EXPECT_EQ(result.width, 2);
    KTEST_EXPECT_EQ(result.height, 2);
    KTEST_EXPECT_EQ(pixels[0], 0x000000FFu);  // haut gauche : bleu
    KTEST_EXPECT_EQ(pixels[1], 0x00FFFFFFu);  // haut droit : blanc
    KTEST_EXPECT_EQ(pixels[2], 0x00FF0000u);  // bas gauche : rouge
    KTEST_EXPECT_EQ(pixels[3], 0x0000FF00u);  // bas droit : vert
}

REGISTER_TEST(media, bmp_invalide, aura::kernel::test::Phase::Userland, 460) {
    std::uint8_t bmp[70]{};
    std::uint32_t pixels[4]{};
    KTEST_EXPECT_FALSE(gfx::Bmp::Decode(bmp, sizeof(bmp), pixels, 960, 600).ok);
    bmp[0] = 'B';
    bmp[1] = 'M';
    KTEST_EXPECT_FALSE(gfx::Bmp::Decode(bmp, 20, pixels, 960, 600).ok);
    KTEST_EXPECT_FALSE(gfx::Bmp::Decode(bmp, sizeof(bmp), pixels, 1, 1).ok);
}
