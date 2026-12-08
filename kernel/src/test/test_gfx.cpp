/**
 * @file test_gfx.cpp
 * @brief Tests de la surface d'affichage materielle.
 */

#include "gfx/framebuffer.hpp"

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
    KTEST_EXPECT((info.bpp == 24u || info.bpp == 32u));
    KTEST_EXPECT_GE(info.pitch, info.width * 3u);

    const auto pixel = screen.SetPixel(0, 0, kernel::gfx::Pixel::FromXrgb(0x123456));
    KTEST_EXPECT(pixel.IsOk());
    KTEST_EXPECT(screen.SetPixel(info.width, 0, kernel::gfx::Pixel{}).IsError());

    std::uint32_t image[4] = {0x00FF0000, 0x0000FF00, 0x000000FF, 0x00FFFFFF};
    const auto presented = screen.Present(image, 2, 2, 8);
    KTEST_EXPECT(presented.IsOk());
    KTEST_EXPECT(screen.Present(image, info.width + 1, 2, 8).IsError());
}
