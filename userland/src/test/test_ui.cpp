#include <new>
/**
 * @file test_ui.cpp
 * @brief Tests du canevas, des widgets et du terminal.
 */

#include "gfx/canvas.hpp"
#include "gfx/display_layout.hpp"
#include "ui/terminal_view.hpp"
#include "ui/widgets.hpp"

#include "test/framework.hpp"

namespace core = aura::core;
namespace gfx = aura::gfx;
namespace ui = aura::ui;

namespace {

    std::uint32_t g_pixels[160 * 100]{};
    alignas(ui::TerminalView) std::uint8_t g_terminal_storage[sizeof(ui::TerminalView)]{};
    int g_clicks = 0;

    void OnClick(void*) {
        ++g_clicks;
    }

    char g_submitted[64]{};

    void OnSubmit(void*, core::StringView line) {
        std::size_t index = 0;
        while (index < line.Size() && index + 1 < sizeof(g_submitted)) {
            g_submitted[index] = line[index];
            ++index;
        }
        g_submitted[index] = '\0';
    }

} /* namespace */

REGISTER_TEST(ui, canevas_primitives, kernel::test::Phase::Userland, 100) {
    gfx::Canvas canvas{g_pixels, 160, 100, 160};
    canvas.Clear(gfx::Color::Rgb(0x101010));
    KTEST_EXPECT_EQ(canvas.Pixel(0, 0).Xrgb(), 0x101010u);

    canvas.FillRect(gfx::Rect{10, 10, 20, 20}, gfx::Color::Rgb(0xFF0000));
    KTEST_EXPECT_EQ(canvas.Pixel(15, 15).Xrgb(), 0xFF0000u);
    KTEST_EXPECT_EQ(canvas.Pixel(5, 5).Xrgb(), 0x101010u);

    const std::uint64_t before = canvas.Checksum();
    canvas.DrawText(4, 40, "Aura", gfx::Color::Rgb(0xFFFFFF));
    KTEST_EXPECT_NE(canvas.Checksum(), before);
    KTEST_EXPECT_EQ(gfx::Canvas::TextWidth("abc"), 24);

    const std::uint64_t first = canvas.Checksum();
    canvas.Clear(gfx::Color::Rgb(0x101010));
    canvas.FillRect(gfx::Rect{10, 10, 20, 20}, gfx::Color::Rgb(0xFF0000));
    canvas.DrawText(4, 40, "Aura", gfx::Color::Rgb(0xFFFFFF));
    KTEST_EXPECT_EQ(canvas.Checksum(), first);
}

REGISTER_TEST(ui, bouton_evenements, kernel::test::Phase::Userland, 110) {
    g_clicks = 0;
    ui::Button button{"Tester"};
    button.Arrange(gfx::Rect{0, 0, 120, 32});
    button.SetCallback(&OnClick, nullptr);

    ui::Event down = ui::MouseEvent(ui::EventType::MouseDown,
                                    gfx::Point{10, 10}, ui::LEFT);
    KTEST_EXPECT(button.OnEvent(down));
    ui::Event up = ui::MouseEvent(ui::EventType::MouseUp, gfx::Point{10, 10}, 0);
    KTEST_EXPECT(button.OnEvent(up));
    KTEST_EXPECT_EQ(g_clicks, 1);

    ui::Event outside = ui::MouseEvent(ui::EventType::MouseDown,
                                       gfx::Point{300, 300}, ui::LEFT);
    KTEST_EXPECT_FALSE(button.OnEvent(outside));
    KTEST_EXPECT_EQ(g_clicks, 1);
}

REGISTER_TEST(ui, conteneur_layout, kernel::test::Phase::Userland, 120) {
    ui::Container column{ui::Container::Direction::Vertical};
    ui::Label first{"un"};
    ui::Label second{"deux"};
    KTEST_ASSERT(column.Add(first));
    KTEST_ASSERT(column.Add(second));
    column.Arrange(gfx::Rect{0, 0, 200, 100});

    KTEST_EXPECT_EQ(first.Bounds().x, 0);
    KTEST_EXPECT_EQ(first.Bounds().width, 200);
    KTEST_EXPECT_EQ(second.Bounds().y, 50);
    KTEST_EXPECT_EQ(column.ChildCount(), 2u);
}

REGISTER_TEST(ui, terminal_saisie, kernel::test::Phase::Userland, 130) {
    auto& terminal = *new (static_cast<void*>(g_terminal_storage)) ui::TerminalView();
    terminal.Arrange(gfx::Rect{0, 0, 400, 240});
    terminal.SetSubmitCallback(&OnSubmit, nullptr);
    terminal.SetFocus(true);
    terminal.Write("bonjour\n");
    KTEST_EXPECT(terminal.LineCount() >= 2);
    KTEST_EXPECT(terminal.Line(0) == core::StringView{"bonjour"});

    g_submitted[0] = '\0';
    ui::Event l = ui::KeyEvent(static_cast<ui::Key>('l'), true, 'l');
    ui::Event s = ui::KeyEvent(static_cast<ui::Key>('s'), true, 's');
    ui::Event enter = ui::KeyEvent(ui::Key::Enter, true, 0);
    KTEST_EXPECT(terminal.OnEvent(l));
    KTEST_EXPECT(terminal.OnEvent(s));
    KTEST_EXPECT(terminal.OnEvent(enter));
    KTEST_EXPECT(core::StringView{g_submitted} == core::StringView{"ls"});
}

REGISTER_TEST(ui, adaptation_4k, kernel::test::Phase::Userland, 140) {
    const gfx::DisplayLayout uhd = gfx::LayoutFor(gfx::Size{3840, 2160});
    KTEST_EXPECT_EQ(uhd.logical.width, 1920);
    KTEST_EXPECT_EQ(uhd.logical.height, 1080);
    KTEST_EXPECT_EQ(uhd.destination.width, 3840);
    KTEST_EXPECT_EQ(uhd.destination.height, 2160);
    KTEST_EXPECT_EQ(uhd.ScaleX10(), 20);
    const gfx::Point centre = uhd.ToLogical(gfx::Point{1920, 1080});
    KTEST_EXPECT_EQ(centre.x, 960);
    KTEST_EXPECT_EQ(centre.y, 540);

    const gfx::DisplayLayout hd = gfx::LayoutFor(gfx::Size{1920, 1080});
    KTEST_EXPECT_EQ(hd.logical.width, 1920);
    KTEST_EXPECT_EQ(hd.ScaleX10(), 10);

    const gfx::DisplayLayout svga = gfx::LayoutFor(gfx::Size{800, 600});
    KTEST_EXPECT_EQ(svga.logical.width, 800);
    KTEST_EXPECT_EQ(svga.logical.height, 600);
    KTEST_EXPECT_EQ(svga.destination.width, 800);

    // Un ecran 16:10 reste 16:10 dans l'espace logique ; seule la taille
    // diminue, sans bande inutile.
    const gfx::DisplayLayout wide = gfx::LayoutFor(gfx::Size{2560, 1600});
    KTEST_EXPECT_EQ(wide.logical.height, 1080);
    KTEST_EXPECT_LT(wide.logical.width, 1920);
    KTEST_EXPECT_EQ(wide.destination.width, 2560);
    KTEST_EXPECT_EQ(wide.destination.height, 1600);
}
