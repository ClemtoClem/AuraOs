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

    canvas.FillRect(gfx::Rect<std::int32_t>{10, 10, 20, 20}, gfx::Color::Rgb(0xFF0000));
    KTEST_EXPECT_EQ(canvas.Pixel(15, 15).Xrgb(), 0xFF0000u);
    KTEST_EXPECT_EQ(canvas.Pixel(5, 5).Xrgb(), 0x101010u);

    const std::uint64_t before = canvas.Checksum();
    canvas.DrawText(4, 40, "Aura", gfx::Color::Rgb(0xFFFFFF));
    KTEST_EXPECT_NE(canvas.Checksum(), before);
    KTEST_EXPECT_EQ(gfx::Canvas::TextWidth("abc"), 24);

    const std::uint64_t first = canvas.Checksum();
    canvas.Clear(gfx::Color::Rgb(0x101010));
    canvas.FillRect(gfx::Rect<std::int32_t>{10, 10, 20, 20}, gfx::Color::Rgb(0xFF0000));
    canvas.DrawText(4, 40, "Aura", gfx::Color::Rgb(0xFFFFFF));
    KTEST_EXPECT_EQ(canvas.Checksum(), first);
}

REGISTER_TEST(ui, bouton_evenements, kernel::test::Phase::Userland, 110) {
    g_clicks = 0;
    ui::Button button{"Tester"};
    button.Arrange(gfx::Rect<std::int32_t>{0, 0, 120, 32});
    button.SetCallback(&OnClick, nullptr);

    ui::Event down = ui::MouseEvent(ui::EventType::MouseDown,
                                    gfx::Point<std::int32_t>{10, 10}, ui::LEFT);
    KTEST_EXPECT(button.OnEvent(down));
    ui::Event up = ui::MouseEvent(ui::EventType::MouseUp, gfx::Point<std::int32_t>{10, 10}, 0);
    KTEST_EXPECT(button.OnEvent(up));
    KTEST_EXPECT_EQ(g_clicks, 1);

    ui::Event outside = ui::MouseEvent(ui::EventType::MouseDown,
                                       gfx::Point<std::int32_t>{300, 300}, ui::LEFT);
    KTEST_EXPECT_FALSE(button.OnEvent(outside));
    KTEST_EXPECT_EQ(g_clicks, 1);
}

REGISTER_TEST(ui, conteneur_layout, kernel::test::Phase::Userland, 120) {
    ui::Container column{ui::Container::Direction::Vertical};
    ui::Label first{"un"};
    ui::Label second{"deux"};
    KTEST_ASSERT(column.Add(first));
    KTEST_ASSERT(column.Add(second));
    column.Arrange(gfx::Rect<std::int32_t>{0, 0, 200, 100});

    KTEST_EXPECT_EQ(first.Bounds().x, 0);
    KTEST_EXPECT_EQ(first.Bounds().width, 200);
    KTEST_EXPECT_EQ(second.Bounds().y, 50);
    KTEST_EXPECT_EQ(column.ChildCount(), 2u);
}

REGISTER_TEST(ui, terminal_saisie, kernel::test::Phase::Userland, 130) {
    auto& terminal = *new (static_cast<void*>(g_terminal_storage)) ui::TerminalView();
    terminal.Arrange(gfx::Rect<std::int32_t>{0, 0, 400, 240});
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
    const gfx::DisplayLayout uhd = gfx::LayoutFor(gfx::Size<std::int32_t>{3840, 2160});
    KTEST_EXPECT_EQ(uhd.logical.width, 1920);
    KTEST_EXPECT_EQ(uhd.logical.height, 1080);
    KTEST_EXPECT_EQ(uhd.destination.width, 3840);
    KTEST_EXPECT_EQ(uhd.destination.height, 2160);
    KTEST_EXPECT_EQ(uhd.ScaleX10(), 20);
    const gfx::Point<std::int32_t> centre = uhd.ToLogical(gfx::Point<std::int32_t>{1920, 1080});
    KTEST_EXPECT_EQ(centre.x, 960);
    KTEST_EXPECT_EQ(centre.y, 540);

    const gfx::DisplayLayout hd = gfx::LayoutFor(gfx::Size<std::int32_t>{1920, 1080});
    KTEST_EXPECT_EQ(hd.logical.width, 1920);
    KTEST_EXPECT_EQ(hd.ScaleX10(), 10);

    const gfx::DisplayLayout svga = gfx::LayoutFor(gfx::Size<std::int32_t>{800, 600});
    KTEST_EXPECT_EQ(svga.logical.width, 800);
    KTEST_EXPECT_EQ(svga.logical.height, 600);
    KTEST_EXPECT_EQ(svga.destination.width, 800);

    // Un ecran 16:10 reste 16:10 dans l'espace logique ; seule la taille
    // diminue, sans bande inutile.
    const gfx::DisplayLayout wide = gfx::LayoutFor(gfx::Size<std::int32_t>{2560, 1600});
    KTEST_EXPECT_EQ(wide.logical.height, 1080);
    KTEST_EXPECT_LT(wide.logical.width, 1920);
    KTEST_EXPECT_EQ(wide.destination.width, 2560);
    KTEST_EXPECT_EQ(wide.destination.height, 1600);
}

#include "ui/widgets.hpp"
#include <type_traits>

namespace {
    template <typename... Types>
    struct AllWidgetsHaveBuilders {
        static constexpr bool value =
            (std::is_base_of_v<ui::Builder, typename Types::Builder> && ...);
    };

    void OnBuilderClick(void*) {}
    void OnBuilderChange(void*) {}

    void CustomizeWidget(ui::Widget& widget, const ui::Theme& theme) {
        widget.SetBackground(theme.palette.surface_hover);
        widget.SetBorder(theme.palette.accent, 1);
    }

    void DrawSmoke(ui::Widget& widget, gfx::Canvas& canvas) {
        const ui::Theme theme = ui::Theme::Dark();
        widget.Arrange(gfx::Rect<std::int32_t>{0, 0, 160, 80});
        widget.Draw(canvas, theme);
    }
} /* namespace */

REGISTER_TEST(ui, builders_tous_les_widgets, kernel::test::Phase::Userland, 150) {
    static_assert(AllWidgetsHaveBuilders<
                      ui::Container, ui::Panel, ui::ScrollView, ui::Grid, ui::Card,
                      ui::Expander, ui::Label, ui::Button, ui::IconButton, ui::Icon,
                      ui::Checkbox, ui::Switch, ui::Slider, ui::TextInput, ui::Toggle,
                      ui::RadioButton, ui::SpacerWidget, ui::ProgressBar, ui::ScrollBar,
                      ui::Digits, ui::ListView, ui::Tree, ui::MenuBar, ui::WindowHeader,
                      ui::AppBar, ui::TabBar, ui::Chips, ui::PathBar, ui::Table,
                      ui::ItemView, ui::PopupMenu, ui::Dialog, ui::Toast, ui::MiniPlayer,
                      ui::Ring, ui::CanvasWidget, ui::TextView, ui::CodeEdit,
                      ui::HexView, ui::MdView, ui::DocView, ui::ImageView, ui::Image,
                      ui::Page, ui::Navigator, ui::RemoteView>::value,
                  "chaque widget doit exposer un Builder derive de ui::Builder");

    auto& panel = *new ui::Panel();
    auto& label = *new ui::Label();
    auto& button = *new ui::Button();
    auto& checkbox = *new ui::Checkbox();
    auto& toggle_switch = *new ui::Switch();
    auto& slider = *new ui::Slider();
    auto& toggle = *new ui::Toggle();
    auto& progress = *new ui::ProgressBar();
    auto& input = *new ui::TextInput();
    auto& tree = *new ui::Tree();
    auto& menu = *new ui::MenuBar();
    auto& header = *new ui::WindowHeader();
    auto& tabs = *new ui::TabBar();
    auto& chips = *new ui::Chips();
    auto& table = *new ui::Table();
    auto& items = *new ui::ItemView();
    auto& textview = *new ui::TextView();
    auto& codeedit = *new ui::CodeEdit();
    auto& hexview = *new ui::HexView();
    auto& mdview = *new ui::MdView();
    auto& docview = *new ui::DocView();
    auto& imageview = *new ui::ImageView();
    auto& image = *new ui::Image();
    auto& ring = *new ui::Ring();
    auto& navigator = *new ui::Navigator();
    auto& remote = *new ui::RemoteView();

    const ui::Theme& theme = ui::Theme::Dark();
    ui::Panel::Builder(panel, theme).Padding(8).Gap(4).Build();
    ui::Label::Builder(label, theme).Text("AuraOS").Role(ui::Role::Accent).Build();
    ui::Button::Builder(button, theme)
        .Text("OK")
        .Primary()
        .OnActivate(&OnBuilderClick, nullptr)
        .Configure(&CustomizeWidget)
        .Build();
    ui::Checkbox::Builder(checkbox, theme).Label("Actif").Checked().Build();
    ui::Switch::Builder(toggle_switch, theme).Label("Service").On().Build();
    ui::Slider::Builder(slider, theme).Range(0, 100).Value(42).Build();
    ui::Toggle::Builder(toggle, theme).Index(0).Build();
    ui::ProgressBar::Builder(progress, theme).Value(64).ShowText().Build();
    ui::TextInput::Builder(input, theme).Text("commande").Placeholder("saisir").Build();
    ui::Tree::Builder(tree, theme).Size(240, 120).Build();
    ui::MenuBar::Builder(menu, theme).Size(320, 30).Build();
    ui::WindowHeader::Builder(header, theme).Size(320, 32).Build();
    ui::TabBar::Builder(tabs, theme).Size(320, 36).Build();
    ui::Chips::Builder(chips, theme).Size(320, 40).Build();
    ui::Table::Builder(table, theme).Size(320, 120).Build();
    ui::ItemView::Builder(items, theme).Size(320, 120).Build();
    ui::TextView::Builder(textview, theme).Size(320, 120).Build();
    ui::CodeEdit::Builder(codeedit, theme).Size(320, 120).Build();
    ui::HexView::Builder(hexview, theme).Size(320, 120).Build();
    ui::MdView::Builder(mdview, theme).Size(320, 120).Build();
    ui::DocView::Builder(docview, theme).Size(320, 120).Build();
    ui::ImageView::Builder(imageview, theme).Size(320, 120).Build();
    ui::Image::Builder(image, theme).Size(320, 120).Build();
    ui::Ring::Builder(ring, theme).Size(120, 120).Build();
    ui::Navigator::Builder(navigator, theme).Size(320, 240).Build();
    ui::RemoteView::Builder(remote, theme).Size(320, 120).Build();

    KTEST_EXPECT_EQ(label.Text(), core::StringView{"AuraOS"});
    KTEST_EXPECT_EQ(button.Text(), core::StringView{"OK"});
    KTEST_EXPECT(checkbox.Checked());
    KTEST_EXPECT(toggle_switch.IsOn());
    KTEST_EXPECT_EQ(progress.Value(), 64u);

    gfx::Canvas canvas{g_pixels, 160, 80, 160};
    canvas.Clear(gfx::Color::Rgb(0x101010));
    DrawSmoke(button, canvas);
    DrawSmoke(checkbox, canvas);
    DrawSmoke(toggle_switch, canvas);
    DrawSmoke(progress, canvas);
    DrawSmoke(ring, canvas);
    DrawSmoke(tabs, canvas);
    DrawSmoke(chips, canvas);
    DrawSmoke(textview, canvas);
    (void)OnBuilderChange;
}
