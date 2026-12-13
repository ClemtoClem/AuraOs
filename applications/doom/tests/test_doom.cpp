/**
 * @file test_doom.cpp
 * @brief Tests de fumée du moteur Doom natif.
 *
 * Ces tests s'exécutent dans la phase Userland, avant les services. Ils
 * ouvrent le WAD incrusté, chargent E1M1, avancent quelques tics et dessinent
 * une image complète : le parseur, la simulation, le renderer et la couche de
 * texte fusionnée sont ainsi vérifiés sans lancer de fenêtre.
 */

#include <new>

#include "doom/assets.hpp"
#include "doom/game.hpp"
#include "doom/renderer.hpp"
#include "doom/wad.hpp"
#include "gfx/canvas.hpp"
#include "test/framework.hpp"

extern "C" const unsigned char aura_doom_wad_start[];
extern "C" const unsigned char aura_doom_wad_end[];

namespace {

    alignas(64) unsigned char g_wad[sizeof(doom::WadFile)]{};
    alignas(64) unsigned char g_assets[sizeof(doom::AssetStore)]{};
    alignas(64) unsigned char g_renderer[sizeof(doom::Renderer)]{};
    alignas(64) unsigned char g_game[sizeof(doom::Game)]{};
    alignas(64) std::uint32_t g_pixels[320 * 200]{};

} // namespace

REGISTER_TEST(doom, carte_et_simulation, aura::kernel::test::Phase::Userland, 850) {
    auto* wad = new (g_wad) doom::WadFile();
    KTEST_ASSERT_TRUE(wad->Open(aura_doom_wad_start,
                                static_cast<std::size_t>(aura_doom_wad_end -
                                                         aura_doom_wad_start)));
    KTEST_ASSERT_TRUE(wad->ReadMap("E1M1"));
    KTEST_EXPECT_EQ(wad->SectorCount(), std::size_t{85});
    KTEST_EXPECT_EQ(wad->LineCount(), std::size_t{475});
    KTEST_EXPECT_EQ(wad->ThingCount(), std::size_t{138});

    auto* assets = new (g_assets) doom::AssetStore();
    KTEST_ASSERT_TRUE(assets->Open(*wad));
    auto* renderer = new (g_renderer) doom::Renderer();
    KTEST_ASSERT_TRUE(renderer->Initialise(*wad, *assets));
    auto* game = new (g_game) doom::Game();
    KTEST_ASSERT_TRUE(game->Initialise(*wad, *assets, *renderer));

    game->StartNewGame(doom::Difficulty::HurtMePlenty);
    KTEST_EXPECT_EQ(game->CurrentScreen(), doom::Screen::Playing);
    const doom::Vec2 start = game->PlayerState().position;
    const doom::Angle start_angle = game->PlayerState().angle;

    doom::Controls controls{};
    controls.turn_left = true;
    game->SetControls(controls);
    for (std::int32_t i = 0; i < 4; ++i) {
        game->Tick(1000u + static_cast<std::uint64_t>(i) * 30u);
    }
    KTEST_EXPECT_TRUE(game->PlayerState().angle != start_angle);

    controls = doom::Controls{};
    controls.forward = true;
    game->SetControls(controls);
    for (std::int32_t i = 0; i < 8; ++i) {
        game->Tick(2000u + static_cast<std::uint64_t>(i) * 30u);
    }
    KTEST_EXPECT_TRUE(game->PlayerState().position.x != start.x ||
                       game->PlayerState().position.y != start.y);

    controls = doom::Controls{};
    controls.fire = true;
    game->SetControls(controls);
    for (std::int32_t i = 0; i < 8; ++i) {
        game->Tick(3000u + static_cast<std::uint64_t>(i) * 30u);
    }
    KTEST_EXPECT_TRUE(game->PlayerState().ammo[0] < 50);

    aura::gfx::Canvas canvas(g_pixels, 320, 200, 320);
    game->Draw(canvas);
    KTEST_EXPECT_TRUE(g_pixels[100 * 320 + 160] != 0);
}

REGISTER_TEST(doom, assets, aura::kernel::test::Phase::Userland, 851) {
    auto* wad = new (g_wad) doom::WadFile();
    KTEST_ASSERT_TRUE(wad->Open(aura_doom_wad_start,
                                static_cast<std::size_t>(aura_doom_wad_end -
                                                         aura_doom_wad_start)));
    auto* assets = new (g_assets) doom::AssetStore();
    KTEST_ASSERT_TRUE(assets->Open(*wad));
    KTEST_EXPECT_TRUE(assets->TextureNamed("STARTAN3") != nullptr);
    KTEST_EXPECT_TRUE(assets->FlatNamed("FLOOR4_8") != nullptr);
    KTEST_EXPECT_TRUE(assets->SpriteFrame("POSS", 'A', 1) != nullptr);
    KTEST_EXPECT_TRUE(assets->StatusBar() != nullptr);
    KTEST_EXPECT_TRUE(assets->TitlePicture() != nullptr);
    KTEST_EXPECT_TRUE(assets->SkyTexture() != nullptr);
}
