/**
 * @file test_gfx.cpp
 * @brief Tests de la surface d'affichage materielle.
 */

#include "gfx/framebuffer.hpp"
#include "gfx/boot_screen.hpp"
#include "gfx/font_cp437.hpp"
#include "gfx/splash.hpp"

#include "hal/display.hpp"
#include "memory/core/memory_medium.hpp"
#include "test/framework.hpp"

REGISTER_TEST(gfx, surface_lineaire, aura::kernel::test::Phase::Gfx, 10) {
    auto& screen = aura::kernel::gfx::Screen();
    if (!screen.IsReady()) {
        // `make test` peut tourner sans carte graphique : l'absence est un cas
        // legitime, pas un echec. L'initialisation doit alors avoir echoue
        // proprement, ce que le journal d'amorcage montre.
        KTEST_EXPECT_FALSE(screen.Info().ready);
        return;
    }

    const auto& info = screen.Info();
    KTEST_EXPECT_GT(info.width, 0u);
    KTEST_EXPECT_GT(info.height, 0u);
    KTEST_EXPECT((info.bpp == 16u || info.bpp == 24u || info.bpp == 32u));
    KTEST_EXPECT_GE(info.pitch, info.width * 2u);

    const auto pixel = screen.SetPixel(0, 0, aura::kernel::gfx::Pixel::FromXrgb(0x123456));
    KTEST_EXPECT(pixel.IsOk());
    KTEST_EXPECT(screen.SetPixel(info.width, 0, aura::kernel::gfx::Pixel{}).IsError());

    std::uint32_t image[4] = {0x00FF0000, 0x0000FF00, 0x000000FF, 0x00FFFFFF};
    const auto presented = screen.Present(image, 2, 2, 8);
    KTEST_EXPECT(presented.IsOk());
    KTEST_EXPECT(screen.Present(image, info.width + 1, 2, 8).IsError());

    // Mise a l'echelle logique : une petite image doit remplir l'ecran sans
    // depasser et sans laisser de bande non initialisee.
    KTEST_EXPECT(screen.PresentScaled(image, 2, 2, 8).IsOk());
    // La presentation partielle doit accepter un rectangle valide et refuser
    // un debordement, sans dependre de la resolution physique.
    KTEST_EXPECT(screen.PresentScaledRegion(image, 2, 2, 8, 1, 1, 1, 1).IsOk());
    KTEST_EXPECT(screen.PresentScaledRegion(image, 2, 2, 8, 2, 0, 1, 1).IsError());
    KTEST_EXPECT(screen.PresentScaledRegion(image, 2, 2, 8, 0, 0, 0, 1).IsError());
    // L'image de test vient de couvrir tout l'ecran : le splash doit retrouver
    // son fond avant que l'amorcage ne continue.
    aura::kernel::gfx::Splash::Refresh();
    KTEST_EXPECT(screen.FillRect(0, 0, 4, 4,
                                 aura::kernel::gfx::Pixel::FromXrgb(0x112233)).IsOk());
    KTEST_EXPECT(screen.FillRect(0, 0, 0, 4,
                                 aura::kernel::gfx::Pixel{}).IsError());
    KTEST_EXPECT(screen.DrawText(0, 0, "AuraOS", aura::kernel::gfx::Pixel{}, 2).IsOk());
    KTEST_EXPECT(screen.DrawText(0, 0, nullptr, aura::kernel::gfx::Pixel{}, 2).IsError());
}

REGISTER_TEST(gfx, le_framebuffer_est_un_support_memoire, aura::kernel::test::Phase::Gfx, 30) {
    if (!aura::kernel::gfx::Screen().IsReady()) {
        return;
    }

    const auto medium = aura::kernel::memory::MemoryMedia().Find("fb0");
    KTEST_ASSERT_TRUE(medium.IsSome());
    KTEST_EXPECT_EQ(medium.Unwrap()->Kind(),
                    aura::kernel::memory::MemoryMediumKind::Framebuffer);
    KTEST_EXPECT_EQ(medium.Unwrap()->Traits().access,
                    aura::kernel::memory::MediumAccess::ReadWrite);

    const auto attributes =
        aura::kernel::memory::AttributesForMedium(*medium.Unwrap());
    KTEST_EXPECT_EQ(attributes.type, aura::kernel::memory::MemoryType::WriteCombining);
    KTEST_EXPECT_EQ(attributes.permissions,
                    aura::kernel::memory::MemoryPermissions::ReadWrite);
}

REGISTER_TEST(gfx, changement_de_mode, aura::kernel::test::Phase::Gfx, 40) {
    if (!aura::kernel::gfx::Screen().IsReady() || !HAL::Display::IsSupported()) {
        return;
    }

    auto& screen = aura::kernel::gfx::Screen();
    const aura::kernel::gfx::DisplayInfo original = screen.Info();

    const auto changed = screen.SetMode(1024, 768, 32);
    // Certaines cartes (virtio-vga) repondent a l'identification VBE sans
    // appliquer le mode : la definition s'y regle par virtio-gpu. Le test ne
    // porte que sur une carte qui honore reellement VBE.
    if (changed.IsError() && changed.Error() == aura::kernel::gfx::GfxError::NotImplemented) {
        return;
    }
    KTEST_ASSERT_TRUE(changed.IsOk());
    KTEST_EXPECT_EQ(screen.Info().width, 1024u);
    KTEST_EXPECT_EQ(screen.Info().height, 768u);
    KTEST_EXPECT_EQ(screen.Info().pitch, 1024u * 4u);
    KTEST_EXPECT_TRUE(screen.Fill(aura::kernel::gfx::Pixel::FromXrgb(0x112233)).IsOk());

    // Une demande 4K en 32 bits retombe sur RGB565 si la projection d'origine
    // ne couvre pas 33 Mio : c'est le comportement de la VGA standard.
    const auto full = screen.SetMode(original.width, original.height, 32);
    KTEST_ASSERT_TRUE(full.IsOk());
    KTEST_EXPECT_EQ(screen.Info().width, original.width);
    KTEST_EXPECT_EQ(screen.Info().height, original.height);

    const auto restored = screen.SetMode(original.width, original.height, original.bpp);
    KTEST_ASSERT_TRUE(restored.IsOk());
    KTEST_EXPECT_EQ(screen.Info().width, original.width);
    KTEST_EXPECT_EQ(screen.Info().height, original.height);
}

REGISTER_TEST(gfx, ecran_de_demarrage, aura::kernel::test::Phase::Gfx, 20) {
    namespace boot = aura::kernel::gfx::boot;

    // Placement : 1:1 jusqu'a 1080p, agrandi deux fois en 4K, centre sinon.
    const auto svga = boot::PlacementFor(800, 600);
    KTEST_EXPECT_EQ(svga.width, 800);
    KTEST_EXPECT_EQ(svga.height, 600);
    KTEST_EXPECT_EQ(svga.scale, 1);
    const auto uhd = boot::PlacementFor(3840, 2160);
    KTEST_EXPECT_EQ(uhd.width, 1920);
    KTEST_EXPECT_EQ(uhd.height, 1080);
    KTEST_EXPECT_EQ(uhd.scale, 2);
    KTEST_EXPECT_EQ(uhd.x, 0);
    const auto wide = boot::PlacementFor(2560, 1080);
    KTEST_EXPECT_EQ(wide.width, 1920);
    KTEST_EXPECT_EQ(wide.height, 810);
    KTEST_EXPECT_EQ(wide.scale, 1);
    KTEST_EXPECT_EQ(wide.x, 320);
    KTEST_EXPECT_EQ(wide.y, 135);

    // Disposition : tout tient en 800x600, colonne centree.
    const auto layout = boot::Compute(800, 600, boot::STEP_COUNT);
    KTEST_EXPECT(layout.logo.y >= 0);
    KTEST_EXPECT(layout.list.Bottom() <= 600);
    KTEST_EXPECT_EQ(layout.bar.x, (800 - boot::COLUMN_WIDTH) / 2);

    // Progression : le noyau parcourt la premiere part, le userland la suite.
    KTEST_EXPECT_EQ(boot::KernelProgress(0), 0);
    KTEST_EXPECT_EQ(boot::KernelProgress(100), boot::KERNEL_SHARE);
    KTEST_EXPECT_EQ(boot::KernelProgress(150), boot::KERNEL_SHARE);
    KTEST_EXPECT(boot::StepProgress(boot::FIRST_USER_STEP, boot::STEP_COUNT) > boot::KERNEL_SHARE);
    KTEST_EXPECT(boot::StepProgress(boot::STEP_COUNT - 1, boot::STEP_COUNT) < 1000);
    KTEST_EXPECT(boot::StepProgress(2, boot::STEP_COUNT) > boot::StepProgress(1, boot::STEP_COUNT));

    // Rendu : degrade en haut, barre pleine a gauche et vide a droite.
    static std::uint32_t row[boot::MAX_WIDTH];
    boot::State state;
    state.progress = 500;
    boot::RenderRow(row, layout, state, 0);
    KTEST_EXPECT_EQ(row[0], boot::BACKGROUND_TOP);
    boot::RenderRow(row, layout, state, layout.bar.y + layout.bar.height / 2);
    KTEST_EXPECT_EQ(row[layout.bar.x + 20], boot::ACCENT);
    KTEST_EXPECT_EQ(row[layout.bar.x + layout.bar.width - 20], boot::TRACK);

    // L'ecran du noyau attend les pilotes graphiques ; sa barre ne depasse
    // jamais la part du noyau.
    KTEST_EXPECT(aura::kernel::gfx::Splash::Progress() <= boot::KERNEL_SHARE);
}

REGISTER_TEST(gfx, table_unicode_de_la_police, aura::kernel::test::Phase::Gfx, 15) {
    using namespace aura::kernel::gfx;
    // Table triée strictement, indices valides : la dichotomie est juste.
    for (std::uint32_t index = 0; index < UNICODE_GLYPH_COUNT; ++index) {
        KTEST_EXPECT(UNICODE_TO_GLYPH[index].glyph < FONT_GLYPHS);
        if (index > 0) {
            KTEST_EXPECT(UNICODE_TO_GLYPH[index - 1].codepoint < UNICODE_TO_GLYPH[index].codepoint);
        }
    }
    // Les 256 premiers glyphes suivent CP437.
    KTEST_EXPECT_EQ(FindGlyph('A'), 0x41u);
    KTEST_EXPECT_EQ(FindGlyph(0x263A), 0x01u);  // ☺
    KTEST_EXPECT_EQ(FindGlyph(0x00E9), 0x82u);  // é
    KTEST_EXPECT_EQ(FindGlyph(0x2588), 0xDBu);  // █
    KTEST_EXPECT_EQ(FindGlyph(0x2302), 0x7Fu);  // ⌂
    // Au-delà : cyrillique, grec, latin étendu ; formes identiques partagées.
    KTEST_EXPECT_EQ(FindGlyph(0x0410), FindGlyph('A'));  // А cyrillique
    KTEST_EXPECT(FindGlyph(0x0416) >= 256u);              // Ж
    KTEST_EXPECT(FindGlyph(0x1E0C) != GLYPH_MISSING);     // Ḍ
    KTEST_EXPECT_EQ(FindGlyph(0x1F600), GLYPH_MISSING);
    KTEST_EXPECT_EQ(GlyphIndex(0x1F600), GLYPH_REPLACEMENT);
    // Mêmes indices dans les trois tailles : un glyphe plein en 8x16 l'est
    // aussi en 12x24 et 16x32 ; l'espace est vide partout.
    const std::uint16_t block = FindGlyph(0x2588);
    KTEST_EXPECT_EQ(FONT_DATA[block][8], 0xFFu);
    KTEST_EXPECT_EQ(FONT_DATA_24[block][12], 0xFFF0u);
    KTEST_EXPECT_EQ(FONT_DATA_32[block][16], 0xFFFFu);
    for (std::uint32_t row = 0; row < FONT_32_HEIGHT; ++row) {
        KTEST_EXPECT_EQ(FONT_DATA_32[' '][row], 0u);
    }
    // UTF-8 : 1 à 4 octets, séquences invalides remplacées sans déborder.
    const char* text = "A\xC3\xA9\xE2\x98\xBA\xF0\x9F\x98\x80\xC3";
    KTEST_EXPECT_EQ(static_cast<std::uint32_t>(DecodeUtf8(text)), 0x41u);
    KTEST_EXPECT_EQ(static_cast<std::uint32_t>(DecodeUtf8(text)), 0xE9u);
    KTEST_EXPECT_EQ(static_cast<std::uint32_t>(DecodeUtf8(text)), 0x263Au);
    KTEST_EXPECT_EQ(static_cast<std::uint32_t>(DecodeUtf8(text)), 0x1F600u);
    KTEST_EXPECT_EQ(static_cast<std::uint32_t>(DecodeUtf8(text)), 0xFFFDu);
    KTEST_EXPECT_EQ(*text, '\0');
}
