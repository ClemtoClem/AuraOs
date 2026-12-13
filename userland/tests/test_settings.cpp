/**
 * @file test_settings.cpp
 * @brief Aller-retour des parametres systeme et themes nommes.
 */

#include "config/settings.hpp"
#include "ui/theme.hpp"

#include "test/framework.hpp"

namespace {

    namespace config = aura::config;
    namespace ui = aura::ui;

}

REGISTER_TEST(settings, aller_retour_json, aura::kernel::test::Phase::Userland, 430) {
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

    const aura::kernel::lib::StringView path{"/tmp/aura-settings-test.json"};
    aura::kernel::lib::Text error;
    KTEST_ASSERT(config::SaveSettings(written, path, &error));

    config::SystemSettings read;
    KTEST_ASSERT(config::LoadSettings(read, path));
    KTEST_EXPECT_FALSE(read.utc);
    KTEST_EXPECT_FALSE(read.vsync);
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{read.keyboard}, aura::kernel::lib::StringView{"qwerty"});
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{read.language}, aura::kernel::lib::StringView{"en"});
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{read.theme}, aura::kernel::lib::StringView{"light"});

    const config::SystemSettings defaults =
        [] { config::SystemSettings value; return value; }();
    KTEST_EXPECT(defaults.utc);
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{defaults.keyboard}, aura::kernel::lib::StringView{"azerty"});
}

REGISTER_TEST(settings, themes_nommes, aura::kernel::test::Phase::Userland, 440) {
    const ui::Theme dark = ui::Theme::Named(aura::kernel::lib::StringView{"dark"});
    const ui::Theme light = ui::Theme::Named(aura::kernel::lib::StringView{"light"});
    KTEST_EXPECT(dark.palette.background == ui::Theme::Dark().palette.background);
    KTEST_EXPECT(light.palette.background == ui::Theme::Light().palette.background);
    KTEST_EXPECT(dark.palette.background != light.palette.background);
}
