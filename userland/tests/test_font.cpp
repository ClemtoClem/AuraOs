/**
 * @file test_font.cpp
 * @brief Polices : DEFLATE/gzip, PSF 1 et 2, TrueType, OpenType/CFF, rendu
 *        anticrénelé, polices système et robustesse face aux fichiers abîmés.
 *
 * Les vecteurs gzip et PSF ont été produits sur l'hôte (Python, module gzip)
 * puis recopiés ici : ils couvrent les trois types de blocs DEFLATE (stocké,
 * Huffman fixe, Huffman dynamique). Les polices vectorielles sont celles
 * embarquées dans l'image (userland/assets/fonts).
 */

#include "config/settings.hpp"
#include "config/storage.hpp"
#include "gfx/canvas.hpp"
#include "gfx/font.hpp"
#include "gfx/font_assets.hpp"
#include "gfx/font_cp437.hpp"
#include "gfx/font_outline.hpp"
#include "gfx/font_system.hpp"
#include "gfx/inflate.hpp"
#include "kernel/memory.hpp"

#include "test/framework.hpp"

namespace {

    namespace gfx = aura::gfx;
    using aura::kernel::lib::StringView;

    /// Texte pseudo-aléatoire compressé dans GZIP_DYNAMIC (même générateur
    /// que sur l'hôte : LCG de la libc, alphabet biaisé).
    constexpr char ALPHABET[] = "eeeeeaaaasssiiinnttrrluoo dcpmvgfbqhjxyzkw.,EAS";
    constexpr std::size_t TEXT_SIZE = 1200;

    void ExpectedText(std::uint8_t* output, std::size_t count) {
        std::uint32_t state = 12345;
        const std::uint32_t letters = sizeof(ALPHABET) - 1;
        for (std::size_t index = 0; index < count; ++index) {
            state = (state * 1103515245u + 12345u) & 0x7FFFFFFFu;
            output[index] = static_cast<std::uint8_t>(ALPHABET[(state >> 16) % letters]);
        }
    }

    constexpr std::uint8_t GZIP_DYNAMIC[] = {
        0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0xff, 0x0d, 0x94, 0xdd, 0x19, 0x85, 0x20,
        0x08, 0x40, 0x57, 0xb9, 0x03, 0xf8, 0xb5, 0x83, 0x0f, 0x4e, 0xe0, 0x04, 0x98, 0x64, 0xe4, 0x6f,
        0x62, 0x59, 0x4d, 0x7f, 0x79, 0x56, 0x11, 0x0e, 0x07, 0x8e, 0xba, 0x76, 0x18, 0xa8, 0xcc, 0x5c,
        0x7b, 0x0e, 0xbf, 0x0d, 0xc2, 0x81, 0xb4, 0x8f, 0x65, 0xf8, 0xf9, 0x25, 0xd3, 0xce, 0x4a, 0x9a,
        0x91, 0x8a, 0x6f, 0xf4, 0xea, 0x5e, 0xcf, 0xd7, 0xf0, 0x46, 0x40, 0x7d, 0x34, 0xbc, 0x0a, 0x1d,
        0x54, 0x66, 0xa4, 0x00, 0xb8, 0x54, 0x80, 0x83, 0x5d, 0xa5, 0xa2, 0x11, 0x32, 0x76, 0xe4, 0x77,
        0xec, 0xa5, 0x04, 0x7c, 0x35, 0x77, 0xd5, 0xd7, 0x31, 0x3c, 0xb6, 0x10, 0xf7, 0x0b, 0x1c, 0xc5,
        0x86, 0xd6, 0xbf, 0x01, 0xe1, 0xb0, 0x94, 0xdf, 0xc8, 0xfe, 0x4a, 0x27, 0xb4, 0xc3, 0xb8, 0x65,
        0xfb, 0xf9, 0xfb, 0x36, 0x19, 0x3a, 0xac, 0x8d, 0x23, 0xf4, 0x81, 0xad, 0xb0, 0xc9, 0x09, 0x08,
        0x9b, 0x83, 0x55, 0xc9, 0x2d, 0xf7, 0x45, 0xff, 0x3b, 0x6f, 0x05, 0xbb, 0x8f, 0xd5, 0x7f, 0x1f,
        0xcf, 0x62, 0x2d, 0xee, 0xb1, 0x41, 0x5d, 0x2f, 0x73, 0xf4, 0xfa, 0x2e, 0x69, 0x3c, 0xd0, 0x70,
        0xf2, 0x31, 0xae, 0xe5, 0xd7, 0x98, 0x97, 0x17, 0x6a, 0xaf, 0x92, 0x34, 0xfe, 0xb6, 0x34, 0x90,
        0x6c, 0x06, 0x5d, 0x31, 0x58, 0x35, 0x9d, 0x0a, 0x5c, 0x77, 0x44, 0x7b, 0xdd, 0xcf, 0x7d, 0x1e,
        0xb3, 0x23, 0xac, 0xb5, 0x3a, 0xc6, 0x31, 0xf4, 0x5a, 0x79, 0xb5, 0xf1, 0x47, 0xa5, 0x87, 0xee,
        0x71, 0x27, 0x3b, 0x07, 0x9c, 0x95, 0xdb, 0x71, 0x8f, 0xd0, 0x84, 0x01, 0x03, 0x9e, 0xeb, 0x89,
        0x58, 0x79, 0x2b, 0x3d, 0xa9, 0x42, 0x0f, 0xf1, 0xdc, 0xf7, 0x5a, 0x07, 0x4d, 0xa8, 0xa4, 0x62,
        0x81, 0xee, 0xaa, 0xf5, 0xf1, 0x49, 0xd7, 0x9e, 0x07, 0x23, 0x8e, 0xa7, 0xf8, 0xc4, 0x5f, 0xb3,
        0x30, 0xce, 0xc8, 0xe3, 0x82, 0xfe, 0x9e, 0xfd, 0x61, 0x39, 0x69, 0xef, 0x80, 0xb2, 0x1c, 0x12,
        0x74, 0x38, 0x9c, 0xc0, 0x86, 0x6a, 0x47, 0x64, 0xbe, 0x4e, 0xda, 0xc0, 0x72, 0x7f, 0x63, 0x77,
        0x30, 0xdb, 0x13, 0xaf, 0x4b, 0x9d, 0x73, 0x60, 0x58, 0xbf, 0xe7, 0x33, 0xa4, 0x8f, 0x60, 0xf6,
        0x78, 0x8e, 0x25, 0x19, 0x79, 0xae, 0xe1, 0x81, 0x17, 0x0a, 0x35, 0xb2, 0x6d, 0xac, 0xab, 0x01,
        0xaa, 0x51, 0x91, 0x06, 0xfe, 0x68, 0xb3, 0x92, 0xe7, 0xa6, 0x9e, 0xcd, 0xef, 0x1e, 0x0a, 0x63,
        0xba, 0x20, 0x17, 0x96, 0xd2, 0x6f, 0xd8, 0x7e, 0xaa, 0xdd, 0x08, 0x36, 0x16, 0xa4, 0xa5, 0x87,
        0x02, 0xca, 0x84, 0x22, 0x95, 0x45, 0x46, 0xe3, 0xaf, 0xa5, 0x40, 0x39, 0xc6, 0x54, 0xbc, 0x62,
        0x6a, 0xf7, 0xed, 0xa6, 0xf3, 0xaf, 0x93, 0xc0, 0x35, 0x43, 0x44, 0x00, 0x61, 0xfb, 0xd1, 0x0c,
        0x79, 0xa3, 0x59, 0x13, 0xa9, 0x7d, 0x07, 0x08, 0x70, 0x55, 0xa0, 0x9d, 0x0d, 0x93, 0xcb, 0xaa,
        0x40, 0x9c, 0xcc, 0x9c, 0x4f, 0x3d, 0x0d, 0xdd, 0x82, 0xbd, 0x21, 0x66, 0x82, 0xf4, 0x76, 0x46,
        0x1d, 0xc1, 0xfd, 0x14, 0x8b, 0x20, 0x95, 0x76, 0x9c, 0xda, 0x6d, 0xd2, 0x8c, 0x04, 0xe3, 0xad,
        0x16, 0xef, 0xa2, 0xaa, 0xea, 0xf4, 0x3e, 0x0f, 0x96, 0x90, 0x2f, 0x47, 0x4a, 0x99, 0x03, 0xb1,
        0x80, 0x01, 0x09, 0x2d, 0x9f, 0x96, 0xdf, 0xf7, 0xcd, 0x4e, 0x17, 0x40, 0x5d, 0xe0, 0xd6, 0x0f,
        0xa4, 0x56, 0xf7, 0x0e, 0x7c, 0x00, 0x96, 0x67, 0x6c, 0xed, 0x4e, 0x59, 0x44, 0x96, 0x0c, 0x97,
        0xa4, 0x08, 0xa4, 0x7b, 0x92, 0xd3, 0x11, 0xa9, 0x1b, 0xbe, 0x76, 0xf9, 0xc2, 0xe8, 0x0c, 0x6c,
        0xc9, 0xd8, 0x38, 0x0c, 0x91, 0x9e, 0x45, 0x9c, 0xf5, 0xde, 0x98, 0xb2, 0xe1, 0xd5, 0x08, 0x4d,
        0xe8, 0x77, 0x7d, 0xa0, 0x17, 0xed, 0x72, 0x64, 0x39, 0x73, 0x0b, 0x4f, 0x41, 0x38, 0x22, 0x9d,
        0x0b, 0x11, 0x3f, 0x3d, 0x62, 0x30, 0xd4, 0xaa, 0x1e, 0x63, 0x33, 0x8b, 0x07, 0xc3, 0xb8, 0x00,
        0x8e, 0x83, 0xa1, 0x5a, 0x86, 0xe3, 0x59, 0xb5, 0x40, 0x72, 0x11, 0x4f, 0xbd, 0xe7, 0x63, 0x51,
        0x9b, 0x6b, 0x3a, 0xdf, 0x5f, 0xb6, 0x1b, 0x93, 0x6f, 0x8d, 0x77, 0x4a, 0x0e, 0xc5, 0xf0, 0x6d,
        0xb0, 0x60, 0xfc, 0xf9, 0x78, 0x70, 0x91, 0x10, 0x73, 0xe7, 0x24, 0x8e, 0x63, 0x25, 0x5b, 0xca,
        0xf9, 0x1e, 0x28, 0x2a, 0x0b, 0xa8, 0x37, 0xd0, 0xc8, 0xf4, 0xe1, 0xe8, 0xf3, 0xe3, 0x55, 0x02,
        0x9f, 0xd1, 0x6c, 0x54, 0xb0, 0x3d, 0xaf, 0xd4, 0x76, 0x2e, 0x79, 0x6a, 0x01, 0x33, 0x6d, 0x83,
        0xdb, 0x09, 0x79, 0xa0, 0x94, 0xee, 0xe4, 0x87, 0xe5, 0x19, 0x7c, 0xc5, 0xea, 0x08, 0x49, 0x6f,
        0x9b, 0x4a, 0x8c, 0xfe, 0xac, 0x57, 0xa7, 0x4f, 0xd7, 0x78, 0x28, 0xaf, 0x28, 0x7a, 0x83, 0x50,
        0xf2, 0x1d, 0xee, 0x4f, 0x50, 0xf5, 0x8f, 0x59, 0xda, 0xb8, 0xfe, 0xb6, 0x12, 0x59, 0xa3, 0xba,
        0x6f, 0x5e, 0x64, 0xb8, 0xcb, 0x5a, 0x8b, 0xa3, 0x21, 0x23, 0x8f, 0x62, 0x76, 0xdb, 0x37, 0x12,
        0x97, 0x5d, 0x9d, 0xfa, 0xd1, 0x26, 0x0a, 0x31, 0x8d, 0x41, 0x2a, 0xa6, 0x6f, 0xa6, 0xc1, 0x00,
        0x1b, 0x85, 0x44, 0x00, 0x49, 0x57, 0x3f, 0xbc, 0x69, 0xaf, 0x56, 0x23, 0xa0, 0xe2, 0xfb, 0xfc,
        0xfd, 0xa2, 0xef, 0xaf, 0x59, 0xec, 0xa7, 0x65, 0x1c, 0x73, 0xaf, 0x36, 0xb1, 0xec, 0x10, 0xd3,
        0xab, 0x33, 0xb2, 0x49, 0x7a, 0xf9, 0x5d, 0x0c, 0x7e, 0x74, 0x1d, 0xa6, 0xdc, 0x2e, 0xa2, 0x2d,
        0x5b, 0x59, 0x38, 0xe2, 0x3f, 0x4a, 0x3f, 0xd0, 0x26, 0xbc, 0xbf, 0x45, 0x8d, 0x53, 0xfd, 0x01,
        0x3e, 0xba, 0x00, 0x13, 0xb0, 0x04, 0x00, 0x00,
    };

    constexpr std::uint8_t GZIP_STORED[] = {
        0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0x01, 0x28, 0x00, 0xd7, 0xff, 0x6a,
        0x6f, 0x63, 0x72, 0x61, 0x74, 0x65, 0x2c, 0x45, 0x77, 0x63, 0x72, 0x6d, 0x67, 0x20, 0x66, 0x61,
        0x67, 0x6a, 0x65, 0x69, 0x68, 0x74, 0x2e, 0x74, 0x64, 0x77, 0x7a, 0x6c, 0x45, 0x70, 0x71, 0x6f,
        0x69, 0x41, 0x73, 0x65, 0x69, 0x6e, 0x64, 0xf1, 0x35, 0x16, 0xc2, 0x28, 0x00, 0x00, 0x00,
    };

    constexpr std::uint8_t DEFLATE_FIXED[] = {
        0x4b, 0x4c, 0x4a, 0x4e, 0x84, 0x21, 0x85, 0x8c, 0xd4, 0x9c, 0x9c, 0x7c, 0x64, 0x12, 0x00,
    };

    constexpr std::uint8_t PSF2_FONT[] = {
        0x72, 0xb5, 0x4a, 0x86, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
        0x03, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00, 0x00,
        0xff, 0xc0, 0xff, 0xc0, 0xff, 0xc0, 0xff, 0xc0, 0x80, 0x00, 0x40, 0x00, 0x20, 0x00, 0x00, 0x40,
        0x10, 0x00, 0x20, 0x00, 0x70, 0x00, 0x70, 0x00, 0x3f, 0xff, 0x41, 0xff, 0xc3, 0xa9, 0xfe, 0x65,
        0xcc, 0x81, 0xff,
    };

    constexpr std::uint8_t PSF1_GZ[] = {
        0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0xff, 0x33, 0x63, 0x61, 0x62, 0x62, 0x18,
        0x50, 0x60, 0x63, 0xc3, 0xc0, 0x20, 0xa1, 0xc2, 0x30, 0x0a, 0x06, 0x0c, 0xfc, 0x1f, 0x50, 0x60,
        0x0f, 0xb6, 0xdf, 0x91, 0x61, 0x22, 0xf3, 0xff, 0x51, 0x30, 0x80, 0x00, 0x00, 0x25, 0xe9, 0xae,
        0x7c, 0x0a, 0x04, 0x00, 0x00,
    };


    [[nodiscard]] const gfx::FontAsset* Asset(StringView name) {
        for (std::size_t index = 0; index < gfx::FONT_ASSET_COUNT; ++index) {
            if (StringView{gfx::FONT_ASSETS[index].name} == name) return &gfx::FONT_ASSETS[index];
        }
        return nullptr;
    }

    /// Nombre de pixels de couverture pleine et partielle d'un glyphe.
    void Coverage(const gfx::GlyphImage& image, std::int32_t& full, std::int32_t& partial) {
        full = partial = 0;
        for (std::int32_t index = 0; index < image.width * image.height; ++index) {
            if (image.coverage[index] == 255) ++full;
            else if (image.coverage[index] != 0) ++partial;
        }
    }

    /// Remet les polices système à la police intégrée en fin de test.
    struct RestoreFonts {
        ~RestoreFonts() {
            (void)gfx::SetSystemFont(gfx::FontRole::Interface, gfx::BUILTIN_FONT, gfx::DEFAULT_FONT_SIZE);
            (void)gfx::SetSystemFont(gfx::FontRole::Monospace, gfx::BUILTIN_FONT, gfx::DEFAULT_FONT_SIZE);
        }
    };

} /* namespace */

REGISTER_TEST(font, deflate_et_gzip, aura::kernel::test::Phase::Userland, 160) {
    std::uint8_t expected[TEXT_SIZE];
    ExpectedText(expected, TEXT_SIZE);

    // Huffman dynamique, via gzip (CRC et taille vérifiés).
    KTEST_ASSERT(gfx::IsGzip(GZIP_DYNAMIC, sizeof(GZIP_DYNAMIC)));
    std::uint8_t* output = nullptr;
    std::size_t size = 0;
    KTEST_ASSERT(gfx::Gunzip(GZIP_DYNAMIC, sizeof(GZIP_DYNAMIC), output, size));
    KTEST_EXPECT_EQ(size, TEXT_SIZE);
    KTEST_EXPECT_EQ(memcmp(output, expected, TEXT_SIZE), 0);
    free(output);

    // Bloc stocké.
    KTEST_ASSERT(gfx::Gunzip(GZIP_STORED, sizeof(GZIP_STORED), output, size));
    KTEST_EXPECT_EQ(size, std::size_t{40});
    KTEST_EXPECT_EQ(memcmp(output, expected, 40), 0);
    free(output);

    // Huffman fixe, DEFLATE brut, avec références arrière qui se chevauchent.
    std::uint8_t raw[64]{};
    std::size_t written = 0;
    KTEST_ASSERT(gfx::Inflate(DEFLATE_FIXED, sizeof(DEFLATE_FIXED), raw, sizeof(raw), written));
    const StringView plain{"abcabcabcabc hello hello hello"};
    KTEST_EXPECT_EQ(written, plain.Size());
    KTEST_EXPECT(StringView(reinterpret_cast<const char*>(raw), written) == plain);

    // Sortie trop petite, flux tronqué, CRC faux : échecs propres.
    KTEST_EXPECT_FALSE(gfx::Inflate(DEFLATE_FIXED, sizeof(DEFLATE_FIXED), raw, 10, written));
    KTEST_EXPECT_FALSE(gfx::Inflate(DEFLATE_FIXED, 5, raw, sizeof(raw), written));
    std::uint8_t corrupted[sizeof(GZIP_DYNAMIC)];
    memcpy(corrupted, GZIP_DYNAMIC, sizeof(corrupted));
    corrupted[sizeof(corrupted) - 8] ^= 0x01;  // CRC-32
    KTEST_EXPECT_FALSE(gfx::Gunzip(corrupted, sizeof(corrupted), output, size));
    KTEST_EXPECT(output == nullptr);
    memcpy(corrupted, GZIP_DYNAMIC, sizeof(corrupted));
    corrupted[40] ^= 0x5A;  // données compressées
    KTEST_EXPECT_FALSE(gfx::Gunzip(corrupted, sizeof(corrupted), output, size));
    KTEST_EXPECT_EQ(gfx::Crc32Ieee(reinterpret_cast<const std::uint8_t*>("123456789"), 9), 0xCBF43926u);
}

REGISTER_TEST(font, psf2_et_table_unicode, aura::kernel::test::Phase::Userland, 161) {
    gfx::Font font;
    KTEST_ASSERT_EQ(font.Load(PSF2_FONT, sizeof(PSF2_FONT), false), gfx::FontError::None);
    KTEST_EXPECT(font.Format() == gfx::FontFormat::Psf);
    KTEST_EXPECT(font.IsMonospace());
    KTEST_EXPECT_EQ(font.GlyphCount(), 3u);
    KTEST_EXPECT(font.HasGlyph('A'));
    KTEST_EXPECT(font.HasGlyph(0xE9));       // é, en UTF-8 dans la table
    KTEST_EXPECT_FALSE(font.HasGlyph('e'));  // seulement dans une séquence
    KTEST_EXPECT_FALSE(font.HasGlyph('Z'));

    // 10 pixels de large : deux octets par rangée, pixel de gauche au bit 31.
    gfx::BitmapGlyph glyph;
    // Taille 8 (le minimum) : facteur 2 sur la hauteur native de 4.
    KTEST_ASSERT(font.Bitmap('A', 8, glyph));
    KTEST_EXPECT_EQ(glyph.width, 10);
    KTEST_EXPECT_EQ(glyph.height, 4);
    KTEST_EXPECT_EQ(glyph.scale, 2);
    KTEST_EXPECT_EQ(glyph.Row(0), 0x80000000u);
    KTEST_EXPECT_EQ(glyph.Row(3), 0x00400000u);  // colonne 9
    KTEST_EXPECT_EQ(glyph.Row(4), 0u);            // hors du glyphe

    // Taille 12 : facteur entier 3. Caractère absent : remplacé par '?'.
    KTEST_ASSERT(font.Bitmap('Z', 12, glyph));
    KTEST_EXPECT_EQ(glyph.scale, 3);
    KTEST_EXPECT_EQ(glyph.Row(0), 0xFFC00000u);
    KTEST_EXPECT_EQ(font.LineHeight(12), 12);
    KTEST_EXPECT_EQ(font.Advance('A', 12), 30);

    // Fichier tronqué : refusé sans lecture hors tampon.
    gfx::Font truncated;
    KTEST_EXPECT(truncated.Load(PSF2_FONT, 40, false) == gfx::FontError::Corrupt);
    KTEST_EXPECT_FALSE(truncated.IsValid());
    font.Release();
    KTEST_EXPECT_FALSE(font.IsValid());
}

REGISTER_TEST(font, psf1_compressee, aura::kernel::test::Phase::Userland, 162) {
    gfx::Font font;
    KTEST_ASSERT_EQ(font.Load(PSF1_GZ, sizeof(PSF1_GZ), false), gfx::FontError::None);
    KTEST_EXPECT(font.Format() == gfx::FontFormat::Psf);
    KTEST_EXPECT_EQ(font.GlyphCount(), 256u);
    KTEST_EXPECT_EQ(font.NativeHeight(), 2);
    KTEST_EXPECT(font.HasGlyph(0x0391));  // Alpha grec, même glyphe que A
    gfx::BitmapGlyph glyph;
    KTEST_ASSERT(font.Bitmap(0x0391, 2, glyph));
    KTEST_EXPECT_EQ(glyph.Row(0), 0x18000000u);
    KTEST_EXPECT_EQ(glyph.Row(1), 0x24000000u);
    font.Release();
}

REGISTER_TEST(font, police_integree_trois_tailles, aura::kernel::test::Phase::Userland, 163) {
    namespace kgfx = aura::kernel::gfx;
    gfx::Font& font = gfx::Font::Builtin();
    KTEST_EXPECT(font.IsValid());
    KTEST_EXPECT(font.Format() == gfx::FontFormat::Builtin);
    KTEST_EXPECT(font.HasGlyph(0x0416));    // Ж
    KTEST_EXPECT_FALSE(font.HasGlyph(0x1F600));

    // 16 : 8x16 ; 32 : 16x32 natif (et non 8x16 doublé) ; 48 : 12x24 x2.
    gfx::BitmapGlyph glyph;
    KTEST_ASSERT(font.Bitmap('A', 16, glyph));
    KTEST_EXPECT_EQ(glyph.width, 8);
    KTEST_EXPECT_EQ(glyph.Row(5), static_cast<std::uint32_t>(kgfx::FONT_DATA['A'][5]) << 24);
    KTEST_ASSERT(font.Bitmap('A', 32, glyph));
    KTEST_EXPECT_EQ(glyph.width, 16);
    KTEST_EXPECT_EQ(glyph.scale, 1);
    KTEST_EXPECT_EQ(glyph.Row(10), static_cast<std::uint32_t>(kgfx::FONT_DATA_32['A'][10]) << 16);
    KTEST_ASSERT(font.Bitmap('A', 48, glyph));
    KTEST_EXPECT_EQ(glyph.width, 12);
    KTEST_EXPECT_EQ(glyph.scale, 2);
    // La grille historique est conservée : avance = moitié de la hauteur.
    KTEST_EXPECT_EQ(font.Advance('W', 16), 8);
    KTEST_EXPECT_EQ(font.Advance('W', 32), 16);
    KTEST_EXPECT_EQ(font.Advance('W', 48), 24);
    KTEST_EXPECT_EQ(font.LineHeight(48), 48);
    // Pas de libération possible de la police intégrée.
    font.Release();
    KTEST_EXPECT(gfx::Font::Builtin().IsValid());
}

REGISTER_TEST(font, remplissage_de_contours, aura::kernel::test::Phase::Userland, 163) {
    // Deux carrés côte à côte, loin de l'origine : les intersections d'une
    // sous-ligne doivent être triées dans le repère du bitmap. Coordonnées en
    // pixels x 64, y vers le haut depuis la ligne de base (ligne 16).
    gfx::detail::Rasterizer rasterizer;
    rasterizer.Begin(256, 64, 16 * 256);
    const auto square = [&](std::int32_t x0, std::int32_t x1) {
        rasterizer.MoveTo(x0 * 64, 4 * 64);
        rasterizer.LineTo(x1 * 64, 4 * 64);
        rasterizer.LineTo(x1 * 64, 8 * 64);
        rasterizer.LineTo(x0 * 64, 8 * 64);
        rasterizer.Close();
    };
    square(20, 23);
    square(27, 30);
    std::uint8_t* coverage = nullptr;
    std::int32_t width = 0, height = 0, left = 0, top = 0;
    KTEST_ASSERT(rasterizer.Finish(coverage, width, height, left, top));
    KTEST_ASSERT(coverage != nullptr);
    KTEST_EXPECT_EQ(left, 20);
    KTEST_EXPECT_EQ(top, 8);
    KTEST_EXPECT_EQ(width, 10);
    KTEST_EXPECT_EQ(height, 4);
    const std::uint8_t* row = coverage + 2 * width;
    for (std::int32_t x = 0; x < width; ++x) {
        const bool inside = x < 3 || x >= 7;
        KTEST_EXPECT_EQ(row[x], inside ? 255 : 0);
    }
    free(coverage);

    // Demi-pixel : couverture partielle au bord, enroulement opposé (trou).
    rasterizer.Begin(256, 64, 16 * 256);
    rasterizer.MoveTo(0, 0);
    rasterizer.LineTo(6 * 64, 0);
    rasterizer.LineTo(6 * 64, 6 * 64);
    rasterizer.LineTo(0, 6 * 64);
    rasterizer.Close();
    rasterizer.MoveTo(2 * 64, 2 * 64);  // trou, sens inverse
    rasterizer.LineTo(2 * 64, 4 * 64);
    rasterizer.LineTo(4 * 64, 4 * 64);
    rasterizer.LineTo(4 * 64, 2 * 64);
    rasterizer.Close();
    rasterizer.MoveTo(6 * 64 + 32, 0);  // demi-colonne à droite
    rasterizer.LineTo(7 * 64, 0);
    rasterizer.LineTo(7 * 64, 6 * 64);
    rasterizer.LineTo(6 * 64 + 32, 6 * 64);
    rasterizer.Close();
    KTEST_ASSERT(rasterizer.Finish(coverage, width, height, left, top));
    KTEST_ASSERT(coverage != nullptr);
    KTEST_EXPECT_EQ(width, 7);
    KTEST_EXPECT_EQ(coverage[3 * width + 0], 255);
    KTEST_EXPECT_EQ(coverage[3 * width + 3], 0);    // dans le trou
    KTEST_EXPECT_EQ(coverage[3 * width + 6], 128);  // moitié couverte
    free(coverage);
    rasterizer.Release();

    // Mêmes glyphes que la capture d'écran fautive : le fût du « r » et les
    // deux points du « : » de DejaVu Sans Mono.
    gfx::Font font;
    KTEST_ASSERT_EQ(gfx::OpenFont("DejaVuSansMono.ttf", font), gfx::FontError::None);
    KTEST_EXPECT(font.IsMonospace());
    gfx::GlyphImage image;
    KTEST_ASSERT(font.Render('r', 32, image));
    KTEST_ASSERT(image.coverage != nullptr);
    std::int32_t stem = 0;
    for (std::int32_t x = 0; x < image.width / 2; ++x) {
        stem += image.coverage[(image.height - 2) * image.width + x] == 255 ? 1 : 0;
    }
    KTEST_EXPECT(stem >= 2);
    KTEST_ASSERT(font.Render(':', 32, image));
    KTEST_ASSERT(image.coverage != nullptr);
    std::int32_t middle = 0;
    std::int32_t bottom = 0;
    for (std::int32_t x = 0; x < image.width; ++x) {
        middle += image.coverage[(image.height / 2) * image.width + x];
        bottom += image.coverage[(image.height - 1) * image.width + x];
    }
    KTEST_EXPECT_EQ(middle, 0);
    KTEST_EXPECT(bottom > 0);
    font.Release();
}

REGISTER_TEST(font, truetype_dejavu, aura::kernel::test::Phase::Userland, 164) {
    gfx::Font font;
    KTEST_ASSERT_EQ(gfx::OpenFont("DejaVuSans.ttf", font), gfx::FontError::None);
    KTEST_EXPECT(font.Format() == gfx::FontFormat::TrueType);
    KTEST_EXPECT_FALSE(font.IsMonospace());
    KTEST_EXPECT(font.HasGlyph('A'));
    KTEST_EXPECT(font.HasGlyph(0x0416));   // cyrillique
    KTEST_EXPECT(font.HasGlyph(0x1F600));  // 😀 hors BMP : cmap au format 12
    KTEST_EXPECT_FALSE(font.HasGlyph(0x4E2D));  // 中 : pas de CJK dans DejaVu
    KTEST_EXPECT_EQ(font.LineHeight(16), 16);
    KTEST_EXPECT(font.Advance('i', 32) < font.Advance('M', 32));
    KTEST_EXPECT(font.Advance('M', 32) > 0);

    // « A » à 32 px : un vrai bitmap anticrénelé sous la ligne de base.
    const std::int32_t baseline = font.Baseline(32);
    gfx::GlyphImage image;
    KTEST_ASSERT(font.Render('A', 32, image));
    KTEST_ASSERT(image.coverage != nullptr);
    KTEST_EXPECT(image.width >= 14 && image.width <= 24);
    KTEST_EXPECT(image.height >= 16 && image.height <= 24);
    KTEST_EXPECT(image.top >= 0);
    KTEST_EXPECT(image.top + image.height <= baseline + 1);
    std::int32_t full = 0;
    std::int32_t partial = 0;
    Coverage(image, full, partial);
    KTEST_EXPECT(full > 20);
    KTEST_EXPECT(partial > 10);
    // Le sommet du A est pointu : la rangée du haut est presque vide, celle
    // de la barre horizontale presque pleine.
    std::int32_t top_row = 0;
    for (std::int32_t x = 0; x < image.width; ++x) top_row += image.coverage[x] != 0 ? 1 : 0;
    KTEST_EXPECT(top_row < image.width / 2);

    // Glyphe composite (e + accent) plus haut que « e ».
    gfx::GlyphImage plain;
    KTEST_ASSERT(font.Render('e', 32, plain));
    const std::int32_t plain_top = plain.top;
    const std::int32_t plain_height = plain.height;
    KTEST_ASSERT(font.Render(0xE9, 32, image));
    KTEST_EXPECT(image.top < plain_top);
    KTEST_EXPECT(image.height > plain_height);

    // Espace : pas de contour, image vide mais succès.
    KTEST_ASSERT(font.Render(' ', 32, image));
    KTEST_EXPECT(image.coverage == nullptr);
    font.Release();
}

REGISTER_TEST(font, opentype_cff_biolinum, aura::kernel::test::Phase::Userland, 165) {
    gfx::Font font;
    KTEST_ASSERT_EQ(gfx::OpenFont("LinBiolinum_R.otf", font), gfx::FontError::None);
    KTEST_EXPECT(font.Format() == gfx::FontFormat::OpenType);
    KTEST_EXPECT(font.HasGlyph('g'));
    const std::int32_t baseline = font.Baseline(40);
    gfx::GlyphImage image;
    KTEST_ASSERT(font.Render('O', 40, image));
    KTEST_ASSERT(image.coverage != nullptr);
    std::int32_t full = 0;
    std::int32_t partial = 0;
    Coverage(image, full, partial);
    KTEST_EXPECT(full > 30);
    KTEST_EXPECT(partial > 10);
    // « O » est creux : le centre du bitmap est vide (enroulement non nul).
    KTEST_EXPECT_EQ(image.coverage[(image.height / 2) * image.width + image.width / 2], 0);
    // « g » descend sous la ligne de base (courbes cubiques Type 2).
    KTEST_ASSERT(font.Render('g', 40, image));
    KTEST_EXPECT(image.top + image.height > baseline + 3);
    // Tous les caractères ASCII se rendent sans erreur d'interprétation.
    for (char32_t codepoint = 0x21; codepoint < 0x7F; ++codepoint) {
        KTEST_EXPECT(font.Render(codepoint, 24, image));
    }
    font.Release();
}

REGISTER_TEST(font, polices_corrompues, aura::kernel::test::Phase::Userland, 166) {
    // Garbage, fichier vide, WOFF : formats refusés proprement.
    const std::uint8_t garbage[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    gfx::Font font;
    KTEST_EXPECT(font.Load(garbage, sizeof(garbage), false) == gfx::FontError::UnknownFormat);
    KTEST_EXPECT(font.Load(garbage, 0, false) == gfx::FontError::UnknownFormat);
    const std::uint8_t woff[8] = {'w', 'O', 'F', 'F', 0, 1, 0, 0};
    KTEST_EXPECT(font.Load(woff, sizeof(woff), false) == gfx::FontError::Unsupported);

    // Police tronquée : ses tables dépassent du fichier.
    const gfx::FontAsset* dejavu = Asset("DejaVuSans.ttf");
    const gfx::FontAsset* biolinum = Asset("LinBiolinum_R.otf");
    KTEST_ASSERT(dejavu != nullptr && biolinum != nullptr);
    KTEST_EXPECT(font.Load(dejavu->data, 2000, false) != gfx::FontError::None);
    KTEST_EXPECT_FALSE(font.IsValid());

    // Contours abîmés : des octets inversés dans la seconde moitié du
    // fichier (glyf, CharStrings). Le rendu peut échouer ou être faux, mais
    // ne lit jamais hors du tampon et termine.
    const gfx::FontAsset* assets[2] = {dejavu, biolinum};
    for (const gfx::FontAsset* asset : assets) {
        auto* copy = static_cast<std::uint8_t*>(malloc(asset->Size()));
        KTEST_ASSERT(copy != nullptr);
        memcpy(copy, asset->data, asset->Size());
        std::uint32_t state = 0xC0FFEEu;
        for (std::size_t flip = 0; flip < 4000; ++flip) {
            state = state * 1664525u + 1013904223u;
            const std::size_t offset = asset->Size() / 2 + (state >> 8) % (asset->Size() / 2);
            copy[offset] = static_cast<std::uint8_t>(copy[offset] ^ (state >> 3));
        }
        if (font.Load(copy, asset->Size(), true) == gfx::FontError::None) {  // copie libérée par la police
            gfx::GlyphImage image;
            for (char32_t codepoint = 0x20; codepoint < 0x250; ++codepoint) {
                (void)font.Render(codepoint, 20, image);
            }
        }
        font.Release();
    }
    KTEST_EXPECT(true);
}

REGISTER_TEST(font, designation_des_polices, aura::kernel::test::Phase::Userland, 167) {
    KTEST_EXPECT(gfx::IsValidFontSpec("builtin"));
    KTEST_EXPECT(gfx::IsValidFontSpec("DejaVuSans.ttf"));
    KTEST_EXPECT(gfx::IsValidFontSpec("/etc/aura/fonts/ma-police.otf"));
    KTEST_EXPECT_FALSE(gfx::IsValidFontSpec(""));
    KTEST_EXPECT_FALSE(gfx::IsValidFontSpec("../secret.ttf"));
    KTEST_EXPECT_FALSE(gfx::IsValidFontSpec("/etc/../x.ttf"));
    KTEST_EXPECT_FALSE(gfx::IsValidFontSpec("fonts/x.ttf"));
    KTEST_EXPECT_FALSE(gfx::IsValidFontSpec("a b.ttf"));
    KTEST_EXPECT_FALSE(gfx::IsValidFontSpec("x\".ttf"));
    KTEST_EXPECT(gfx::HasFontExtension("Terminus.PSF.GZ"));
    KTEST_EXPECT_FALSE(gfx::HasFontExtension("image.bmp"));

    gfx::FontEntry entries[16];
    const std::size_t count = gfx::ListFonts(entries, 16);
    KTEST_EXPECT(count >= 3);
    bool found = false;
    for (std::size_t index = 0; index < count; ++index) {
        found = found || (StringView{entries[index].name} == StringView{"DejaVuSansMono.ttf"} &&
                          entries[index].embedded);
    }
    KTEST_EXPECT(found);

    gfx::Font font;
    KTEST_EXPECT(gfx::OpenFont("absente.ttf", font) == gfx::FontError::NotFound);
    KTEST_EXPECT(gfx::OpenFont("../x.ttf", font) == gfx::FontError::NotFound);
}

REGISTER_TEST(font, police_systeme_dans_le_canevas, aura::kernel::test::Phase::Userland, 168) {
    const RestoreFonts restore;
    std::uint32_t pixels[96 * 24]{};
    gfx::Canvas canvas{pixels, 96, 24, 96};

    // Police intégrée : rendu binaire, grille 8 px.
    canvas.Clear(gfx::Color::Rgb(0xFFFFFF));
    canvas.DrawText(0, 0, "Aura", gfx::Color::Rgb(0x000000));
    KTEST_EXPECT_EQ(gfx::Canvas::TextWidth("Aura"), 32);
    KTEST_EXPECT_EQ(gfx::Canvas::LineHeight(), 16);
    bool grey = false;
    for (const std::uint32_t pixel : pixels) grey = grey || (pixel != 0 && pixel != 0xFFFFFF);
    KTEST_EXPECT_FALSE(grey);

    // TrueType : avances proportionnelles, bords anticrénelés.
    KTEST_ASSERT_EQ(gfx::SetSystemFont(gfx::FontRole::Interface, "DejaVuSans.ttf", 16),
                    gfx::FontError::None);
    const std::uint32_t generation = gfx::FontGeneration();
    KTEST_EXPECT(gfx::Canvas::TextWidth("iiii") < gfx::Canvas::TextWidth("MMMM"));
    KTEST_EXPECT_EQ(gfx::Canvas::LineHeight(), 16);
    KTEST_EXPECT_EQ(gfx::Canvas::LineHeight(2), 32);
    canvas.Clear(gfx::Color::Rgb(0xFFFFFF));
    canvas.DrawText(0, 0, "Aura é", gfx::Color::Rgb(0x000000));
    std::int32_t inked = 0;
    for (const std::uint32_t pixel : pixels) {
        grey = grey || (pixel != 0 && pixel != 0xFFFFFF);
        inked += pixel != 0xFFFFFF ? 1 : 0;
    }
    KTEST_EXPECT(grey);
    KTEST_EXPECT(inked > 40);
    // Un symbole absent de DejaVu mais présent dans Terminus est pris dans
    // la police intégrée plutôt que remplacé par « ? ».
    KTEST_EXPECT(gfx::Canvas::TextWidth("\xE2\x95\xAC") > 0);  // ╬

    // Échec de chargement : la police courante reste en place.
    KTEST_EXPECT(gfx::SetSystemFont(gfx::FontRole::Interface, "absente.otf", 16) ==
                 gfx::FontError::NotFound);
    aura::kernel::lib::BasicText<gfx::FONT_SPEC_CAPACITY> spec;
    gfx::SystemFontSpec(gfx::FontRole::Interface, spec);
    KTEST_EXPECT(spec.View() == StringView{"DejaVuSans.ttf"});
    KTEST_EXPECT_EQ(gfx::FontGeneration(), generation);

    // Rôle monospace : grille fixe, même avec une police proportionnelle.
    KTEST_ASSERT_EQ(gfx::SetSystemFont(gfx::FontRole::Monospace, "LinBiolinum_R.otf", 20),
                    gfx::FontError::None);
    const std::int32_t cell = gfx::Canvas::CharWidth(1, gfx::FontRole::Monospace);
    KTEST_EXPECT(cell > 0);
    KTEST_EXPECT_EQ(gfx::Canvas::TextWidth("il|W", 1, gfx::FontRole::Monospace), 4 * cell);
    KTEST_EXPECT_EQ(gfx::Canvas::LineHeight(1, gfx::FontRole::Monospace), 20);
    KTEST_EXPECT(gfx::FontGeneration() != generation);
}

REGISTER_TEST(font, parametres_de_police, aura::kernel::test::Phase::Userland, 169) {
    const StringView path{"/font-settings-test.json"};
    namespace config = aura::config;
    config::SystemSettings settings;
    config::Assign(settings.font, "DejaVuSans.ttf");
    config::Assign(settings.font_mono, "DejaVuSansMono.ttf");
    settings.font_size = 20;
    KTEST_ASSERT(config::SaveSettings(settings, path));
    config::SystemSettings loaded;
    KTEST_ASSERT(config::LoadSettings(loaded, path));
    KTEST_EXPECT(StringView{loaded.font} == StringView{"DejaVuSans.ttf"});
    KTEST_EXPECT(StringView{loaded.font_mono} == StringView{"DejaVuSansMono.ttf"});
    KTEST_EXPECT_EQ(loaded.font_size, 20);

    // Valeurs hors bornes ou désignations dangereuses : défauts.
    KTEST_ASSERT(config::WriteAtomic(
        path, StringView{"{\"font\": \"../../etc/shadow\", \"font_mono\": \"\", \"font_size\": 400}"}));
    KTEST_ASSERT(config::LoadSettings(loaded, path));
    KTEST_EXPECT(StringView{loaded.font} == StringView{gfx::BUILTIN_FONT});
    KTEST_EXPECT(StringView{loaded.font_mono} == StringView{gfx::BUILTIN_FONT});
    KTEST_EXPECT_EQ(loaded.font_size, gfx::DEFAULT_FONT_SIZE);
    (void)config::RemoveFile(path);
}
