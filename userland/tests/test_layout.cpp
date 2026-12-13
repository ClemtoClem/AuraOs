/**
 * @file test_layout.cpp
 * @brief Layout dynamique : flex, invalidation et viewport.
 */

#include "ui/layout.hpp"
#include "ui/widgets.hpp"

#include "test/framework.hpp"

namespace {

    namespace ui = aura::ui;
    namespace gfx = aura::gfx;

}

REGISTER_TEST(layout, flex_et_marges, aura::kernel::test::Phase::Userland, 160) {
    ui::Container column(ui::Container::Direction::Vertical);
    ui::Label first;
    ui::Label second;
    first.SetFlex(1);
    second.SetFlex(3);
    column.Add(first);
    column.Add(second);
    column.SetGap(4);
    column.Arrange(gfx::Rect<std::int32_t>{0, 0, 100, 100});

    KTEST_EXPECT_GE(first.Bounds().height, 20);
    KTEST_EXPECT_GT(second.Bounds().height, first.Bounds().height);
    KTEST_EXPECT_EQ(first.Bounds().y, 0);
    KTEST_EXPECT_EQ(second.Bounds().y, first.Bounds().height + 4);
    KTEST_EXPECT_EQ(second.Bounds().Bottom(), 100);

}

REGISTER_TEST(layout, hote_dynamique, aura::kernel::test::Phase::Userland, 170) {
    ui::Container root(ui::Container::Direction::Horizontal);
    ui::Label left;
    ui::Label right;
    left.SetFlex(1);
    right.SetFlex(2);
    root.Add(left);
    root.Add(right);

    ui::LayoutHost host;
    host.SetRoot(root);
    host.SetViewport(gfx::Rect<std::int32_t>{0, 0, 300, 40});
    KTEST_EXPECT(host.Update());
    KTEST_EXPECT_EQ(left.Bounds().width, 100);
    KTEST_EXPECT_EQ(right.Bounds().width, 200);
    KTEST_EXPECT_FALSE(host.Update());

    host.SetViewport(gfx::Rect<std::int32_t>{0, 0, 150, 40});
    KTEST_EXPECT(host.Dirty());
    KTEST_EXPECT(host.Update());
    KTEST_EXPECT_EQ(left.Bounds().width, 50);
    KTEST_EXPECT_EQ(right.Bounds().width, 100);
}

REGISTER_TEST(layout, en_tete_et_contenu, aura::kernel::test::Phase::Userland, 180) {
    ui::Container root(ui::Container::Direction::Vertical);
    ui::Container header(ui::Container::Direction::Horizontal);
    ui::Label title;
    ui::Button button;
    ui::CanvasView body;
    header.SetPadding(8);
    header.SetGap(8);
    title.SetText("Moniteur");
    title.SetFlex(1);
    button.SetText("Ressources");
    button.SetFlex(0);
    body.SetFlex(1);
    header.Add(title);
    header.Add(button);
    root.Add(header);
    root.Add(body);
    root.Arrange(gfx::Rect<std::int32_t>{0, 0, 600, 400});
    KTEST_EXPECT_LT(header.Bounds().height, 80);
    KTEST_EXPECT_GT(body.Bounds().height, 300);
    KTEST_EXPECT_EQ(header.Bounds().y, 0);
    KTEST_EXPECT_EQ(body.Bounds().y, header.Bounds().height);
}

REGISTER_TEST(layout, shrink_et_minmax, aura::kernel::test::Phase::Userland, 185) {
    ui::Container row(ui::Container::Direction::Horizontal);
    ui::Label left;
    ui::Label right;
    left.SetPreferredWidth(80);
    right.SetPreferredWidth(80);
    left.SetMinWidth(20);
    right.SetMinWidth(20);
    row.Add(left);
    row.Add(right);
    row.Arrange(gfx::Rect<std::int32_t>{0, 0, 100, 20});
    KTEST_EXPECT_EQ(left.Bounds().width, 50);
    KTEST_EXPECT_EQ(right.Bounds().width, 50);

    // Le premier enfant est bloque a son minimum : le second absorbe le reste.
    left.SetMinWidth(70);
    left.InvalidateLayout();
    row.Arrange(gfx::Rect<std::int32_t>{0, 0, 100, 20});
    KTEST_EXPECT_EQ(left.Bounds().width, 70);
    KTEST_EXPECT_EQ(right.Bounds().width, 30);
}

REGISTER_TEST(layout, justify_et_absolu, aura::kernel::test::Phase::Userland, 186) {
    ui::Container row(ui::Container::Direction::Horizontal);
    ui::Label first;
    ui::Label second;
    first.SetPreferredWidth(40);
    second.SetPreferredWidth(40);
    row.SetJustify(ui::Justify::Center);
    row.Add(first);
    row.Add(second);
    row.Arrange(gfx::Rect<std::int32_t>{0, 0, 200, 30});
    KTEST_EXPECT_EQ(first.Bounds().x, 60);
    KTEST_EXPECT_EQ(second.Bounds().x, 100);

    ui::Container root(ui::Container::Direction::Vertical);
    ui::Label anchored;
    anchored.SetPosition(ui::Position::Absolute);
    anchored.SetAnchor(ui::Anchor::BottomRight);
    anchored.SetPreferredWidth(30);
    anchored.SetPreferredHeight(10);
    root.Add(anchored);
    root.Arrange(gfx::Rect<std::int32_t>{0, 0, 200, 100});
    KTEST_EXPECT_EQ(anchored.Bounds().x, 170);
    KTEST_EXPECT_EQ(anchored.Bounds().y, 90);
}

REGISTER_TEST(layout, overflow_et_police, aura::kernel::test::Phase::Userland, 187) {
    ui::Container scroll(ui::Container::Direction::Vertical);
    scroll.SetOverflow(ui::Overflow::Scroll);
    ui::Label long_content;
    long_content.SetPreferredHeight(300);
    scroll.Add(long_content);
    scroll.Arrange(gfx::Rect<std::int32_t>{0, 0, 100, 100});
    KTEST_EXPECT_EQ(scroll.ContentHeight(), 300);
    scroll.SetScrollY(40);
    scroll.Arrange(gfx::Rect<std::int32_t>{0, 0, 100, 100});
    KTEST_EXPECT_EQ(scroll.ScrollY(), 40);
    KTEST_EXPECT_EQ(long_content.Bounds().y, -40);

    scroll.SetScrollY(1000);
    scroll.Arrange(gfx::Rect<std::int32_t>{0, 0, 100, 100});
    KTEST_EXPECT_EQ(scroll.ScrollY(), 200);

    ui::Label title;
    title.SetText("Titre");
    title.MutableStyle().font_size = ui::Dimension::Px(32);
    ui::ResolveFonts(title, 16);
    KTEST_EXPECT_EQ(title.Scale(), 2);
}

REGISTER_TEST(layout, ombre, aura::kernel::test::Phase::Userland, 188) {
    static std::uint32_t pixels[40 * 40]{};
    gfx::Canvas canvas{pixels, 40, 40, 40};
    canvas.Clear(gfx::Color::Rgb(0xFFFFFF));
    ui::Label label;
    label.SetText("");
    label.SetPreferredWidth(10);
    label.SetPreferredHeight(10);
    label.SetShadow(ui::Shadow::Make(8, 6, 6, 6));
    KTEST_EXPECT(label.Style().shadow.enabled);
    KTEST_EXPECT_EQ(label.Style().shadow.blur, 8);
    label.Arrange(gfx::Rect<std::int32_t>{10, 10, 10, 10});
    label.Draw(canvas, ui::Theme::Dark());
    KTEST_EXPECT_NE(pixels[30 * 40 + 30], 0x00FFFFFFu);
}
