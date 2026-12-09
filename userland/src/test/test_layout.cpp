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

REGISTER_TEST(layout, flex_et_marges, kernel::test::Phase::Userland, 160) {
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

REGISTER_TEST(layout, hote_dynamique, kernel::test::Phase::Userland, 170) {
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

REGISTER_TEST(layout, en_tete_et_contenu, kernel::test::Phase::Userland, 180) {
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
