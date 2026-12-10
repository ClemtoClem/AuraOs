/**
 * @file test_gfx.cpp
 * @brief Tests de la surface d'affichage materielle.
 */

#include "gfx/framebuffer.hpp"
#include "gfx/splash.hpp"

#include "memory/core/memory_medium.hpp"
#include "test/framework.hpp"

REGISTER_TEST(gfx, surface_lineaire, kernel::test::Phase::Gfx, 10) {
    auto& screen = kernel::gfx::Screen();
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

    const auto pixel = screen.SetPixel(0, 0, kernel::gfx::Pixel::FromXrgb(0x123456));
    KTEST_EXPECT(pixel.IsOk());
    KTEST_EXPECT(screen.SetPixel(info.width, 0, kernel::gfx::Pixel{}).IsError());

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
    kernel::gfx::Splash::Refresh();
    KTEST_EXPECT(screen.FillRect(0, 0, 4, 4,
                                 kernel::gfx::Pixel::FromXrgb(0x112233)).IsOk());
    KTEST_EXPECT(screen.FillRect(0, 0, 0, 4,
                                 kernel::gfx::Pixel{}).IsError());
    KTEST_EXPECT(screen.DrawText(0, 0, "AuraOS", kernel::gfx::Pixel{}, 2).IsOk());
    KTEST_EXPECT(screen.DrawText(0, 0, nullptr, kernel::gfx::Pixel{}, 2).IsError());
}

REGISTER_TEST(gfx, le_framebuffer_est_un_support_memoire, kernel::test::Phase::Gfx, 30) {
    if (!kernel::gfx::Screen().IsReady()) {
        return;
    }

    const auto medium = kernel::memory::MemoryMedia().Find("fb0");
    KTEST_ASSERT_TRUE(medium.IsSome());
    KTEST_EXPECT_EQ(medium.Unwrap()->Kind(),
                    kernel::memory::MemoryMediumKind::Framebuffer);
    KTEST_EXPECT_EQ(medium.Unwrap()->Traits().access,
                    kernel::memory::MediumAccess::ReadWrite);

    const auto attributes =
        kernel::memory::AttributesForMedium(*medium.Unwrap());
    KTEST_EXPECT_EQ(attributes.type, kernel::memory::MemoryType::WriteCombining);
    KTEST_EXPECT_EQ(attributes.permissions,
                    kernel::memory::MemoryPermissions::ReadWrite);
}

REGISTER_TEST(gfx, splash_4k, kernel::test::Phase::Gfx, 20) {
    const auto svga = kernel::gfx::Splash::MetricsFor(800, 600);
    KTEST_EXPECT_EQ(svga.unit, 1u);
    KTEST_EXPECT_EQ(svga.title_scale, 2u);

    const auto hd = kernel::gfx::Splash::MetricsFor(1920, 1080);
    KTEST_EXPECT_EQ(hd.unit, 1u);
    KTEST_EXPECT_EQ(hd.title_scale, 2u);

    const auto uhd = kernel::gfx::Splash::MetricsFor(3840, 2160);
    KTEST_EXPECT_EQ(uhd.unit, 3u);
    KTEST_EXPECT_EQ(uhd.title_scale, 4u);
    KTEST_EXPECT_EQ(uhd.subtitle_scale, 2u);

    if (kernel::gfx::Screen().IsReady()) {
        KTEST_EXPECT(kernel::gfx::Splash::IsVisible());
        kernel::gfx::Splash::Advance(50, "Test 4K");
        kernel::gfx::Splash::Advance(150, "Borne");
    }
}
