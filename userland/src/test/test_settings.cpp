/**
 * @file test_settings.cpp
 * @brief Aller-retour des parametres systeme et themes nommes.
 */

#include "config/settings.hpp"
#include "ui/theme.hpp"

#include "test/framework.hpp"

namespace {

    namespace config = aura::config;
    namespace core = aura::core;
    namespace ui = aura::ui;

}

REGISTER_TEST(settings, aller_retour_json, kernel::test::Phase::Userland, 430) {
    config::SystemSettings written;
    written.utc = false;
    written.vsync = false;
    const char keyboard[] = "qwerty";
    const char language[] = "en";
    const char theme[] = "light";
    for (std::size_t index = 0; index < sizeof(written.keyboard); ++index) {
        written.keyboard[index] = keyboard[index];
        if (keyboard[index] == '\0') break;
    }
    for (std::size_t index = 0; index < sizeof(written.language); ++index) {
        written.language[index] = language[index];
        if (language[index] == '\0') break;
    }
    for (std::size_t index = 0; index < sizeof(written.theme); ++index) {
        written.theme[index] = theme[index];
        if (theme[index] == '\0') break;
    }

    const core::StringView path{"/tmp/aura-settings-test.json"};
    core::Text error;
    KTEST_ASSERT(config::SaveSettings(written, path, &error));

    config::SystemSettings read;
    KTEST_ASSERT(config::LoadSettings(read, path));
    KTEST_EXPECT_FALSE(read.utc);
    KTEST_EXPECT_FALSE(read.vsync);
    KTEST_EXPECT_EQ(core::StringView{read.keyboard}, core::StringView{"qwerty"});
    KTEST_EXPECT_EQ(core::StringView{read.language}, core::StringView{"en"});
    KTEST_EXPECT_EQ(core::StringView{read.theme}, core::StringView{"light"});

    const config::SystemSettings defaults =
        [] { config::SystemSettings value; return value; }();
    KTEST_EXPECT(defaults.utc);
    KTEST_EXPECT_EQ(core::StringView{defaults.keyboard}, core::StringView{"azerty"});
}

REGISTER_TEST(settings, themes_nommes, kernel::test::Phase::Userland, 440) {
    const ui::Theme dark = ui::Theme::Named(core::StringView{"dark"});
    const ui::Theme light = ui::Theme::Named(core::StringView{"light"});
    KTEST_EXPECT(dark.palette.background == ui::Theme::Dark().palette.background);
    KTEST_EXPECT(light.palette.background == ui::Theme::Light().palette.background);
    KTEST_EXPECT(dark.palette.background != light.palette.background);
}
