/**
 * @file test_factory.cpp
 * @brief Arbre declaratif, arene, identifiants et ancrage absolu.
 */

#include "gfx/canvas.hpp"
#include "ui/factory.hpp"

#include "test/framework.hpp"

namespace {

    namespace gfx = aura::gfx;
    namespace ui = aura::ui;

    alignas(16) unsigned char g_storage[64 * 1024]{};
    alignas(16) std::uint32_t g_pixels[320 * 200]{};

}

REGISTER_TEST(factory, arbre_et_ids, aura::kernel::test::Phase::Userland, 190) {
    ui::Ui context(g_storage, sizeof(g_storage), ui::Theme::Dark());
    ui::WidgetId button_id = 0;
    ui::WidgetId text_id = 0;
    ui::Widget* root_widget = nullptr;
    ui::Widget* absolute_widget = nullptr;

    context.Root(ui::factory::Box().Ref(root_widget).Children({
        ui::factory::Text("Titre").Bold().FontSize(32).Ref(text_id),
        ui::factory::Separator(),
        ui::factory::Row().Gap(6).Children({
            ui::factory::Button("Valider").Ref(button_id),
            ui::factory::Text("statut"),
        }),
        ui::factory::Box()
            .Absolute(ui::Anchor::Center)
            .Width(100)
            .Height(40)
            .Ref(absolute_widget),
    }));

    KTEST_ASSERT(root_widget != nullptr);
    KTEST_EXPECT_NE(button_id, ui::kInvalidWidgetId);
    KTEST_EXPECT_NE(text_id, ui::kInvalidWidgetId);
    KTEST_EXPECT(context.Find(button_id) != nullptr);
    KTEST_EXPECT(context.Find(text_id) != nullptr);

    gfx::Canvas canvas{g_pixels, 320, 200, 320};
    context.Render(canvas);
    KTEST_EXPECT_EQ(root_widget->Bounds().width, 320);
    KTEST_EXPECT_EQ(root_widget->Bounds().height, 200);
    KTEST_ASSERT(absolute_widget != nullptr);
    KTEST_EXPECT_EQ(absolute_widget->Bounds().x, 110);
    KTEST_EXPECT_EQ(absolute_widget->Bounds().y, 80);
    KTEST_EXPECT_EQ(absolute_widget->Bounds().width, 100);
    KTEST_EXPECT_EQ(absolute_widget->Bounds().height, 40);
    KTEST_EXPECT_FALSE(context.Overflowed());
}

namespace {

    void CountClick(void* context, ui::Widget&) {
        ++*static_cast<int*>(context);
    }

}

REGISTER_TEST(factory, bouton_action, aura::kernel::test::Phase::Userland, 193) {
    ui::Button button;
    int clicks = 0;
    button.SetText("OK");
    button.SetOnClick(&CountClick, &clicks);
    button.Arrange(gfx::Rect<std::int32_t>{0, 0, 80, 30});
    const ui::Event down = ui::MouseEvent(ui::EventType::MouseDown,
                                          gfx::Point<std::int32_t>{10, 10}, ui::LEFT);
    const ui::Event up = ui::MouseEvent(ui::EventType::MouseUp,
                                        gfx::Point<std::int32_t>{10, 10}, 0);
    KTEST_EXPECT(button.OnEvent(down));
    KTEST_EXPECT(button.OnEvent(up));
    KTEST_EXPECT_EQ(clicks, 1);
}

REGISTER_TEST(factory, overlay_de_style, aura::kernel::test::Phase::Userland, 195) {
    ui::WidgetStyle style;
    style.background = gfx::Color::Rgb(0x123456);
    style.flags = static_cast<std::uint64_t>(ui::StyleFlag::Background);
    ui::WidgetStyle local;
    local.background = gfx::Color::Rgb(0xFFFFFF);
    // Un widget concret est necessaire pour appeler ApplyStyleOverlay.
    ui::Label label;
    label.SetBackground(local.background);
    label.ApplyStyleOverlay(style);
    KTEST_EXPECT_EQ(label.Style().background.Xrgb(), 0x00123456u);
}
