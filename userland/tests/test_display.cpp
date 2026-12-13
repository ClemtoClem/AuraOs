/**
 * @file test_display.cpp
 * @brief EDID et politique du serveur d'affichage (sorties, disposition,
 *        echelle, rotation).
 */

#include "service/display_config.hpp"

#include "test/framework.hpp"

namespace {

    namespace config = aura::config;
    namespace display = aura::service::display;
    using aura::kernel::gfx::ConnectorType;
    using aura::kernel::gfx::OutputInfo;
    using aura::kernel::gfx::Rotation;
    using aura::kernel::gfx::VideoMode;

    /// EDID minimal : 1920x1080@60 prefere, nom « AURA TEST », 53x30 cm,
    /// extension CEA avec bloc HDMI et VIC 4 (1280x720@60).
    void BuildEdid(std::uint8_t (&edid)[256]) {
        for (std::uint8_t& byte : edid) byte = 0;
        const std::uint8_t header[8] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
        for (int i = 0; i < 8; ++i) edid[i] = header[i];
        edid[8] = 0x10;  // « DEL » : D=4, E=5, L=12
        edid[9] = 0xAC;
        edid[20] = 0x80;
        edid[21] = 53;
        edid[22] = 30;
        // Descripteur detaille 1920x1080, horloge 148,5 MHz, 2200x1125.
        std::uint8_t* dtd = edid + 54;
        dtd[0] = 0x02; dtd[1] = 0x3A;                // 14850 x 10 kHz
        dtd[2] = 0x80; dtd[3] = 0x18; dtd[4] = 0x71; // 1920 actifs, 280 masques
        dtd[5] = 0x38; dtd[6] = 0x2D; dtd[7] = 0x40; // 1080 actifs, 45 masques
        // Nom du moniteur.
        std::uint8_t* name = edid + 72;
        name[3] = 0xFC;
        const char label[] = "AURA TEST\n";
        for (int i = 0; label[i] != '\0'; ++i) name[5 + i] = static_cast<std::uint8_t>(label[i]);
        edid[126] = 1;
        std::uint8_t sum = 0;
        for (int i = 0; i < 127; ++i) sum = static_cast<std::uint8_t>(sum + edid[i]);
        edid[127] = static_cast<std::uint8_t>(0x100 - sum);
        // Extension CEA-861 : bloc video (VIC 4) et bloc fournisseur HDMI.
        std::uint8_t* cea = edid + 128;
        cea[0] = 0x02; cea[1] = 0x03; cea[2] = 4 + 2 + 4;
        cea[4] = (2 << 5) | 1; cea[5] = 4;
        cea[6] = (3 << 5) | 3; cea[7] = 0x03; cea[8] = 0x0C; cea[9] = 0x00;
    }

    [[nodiscard]] OutputInfo Output(const char* name, ConnectorType type, std::uint16_t width,
                                    std::uint16_t height, std::uint16_t width_mm = 0) {
        OutputInfo info{};
        for (int i = 0; name[i] != '\0' && i < 15; ++i) info.name[i] = name[i];
        info.type = type;
        info.connected = true;
        info.edid.modes[0] = VideoMode{width, height, 6000, true};
        info.edid.modes[1] = VideoMode{1280, 720, 6000, false};
        info.edid.modes[2] = VideoMode{1280, 720, 5000, false};
        info.edid.mode_count = 3;
        info.edid.width_mm = width_mm;
        return info;
    }

} /* namespace */

REGISTER_TEST(display, edid_hdmi_et_modes, aura::kernel::test::Phase::Userland, 760) {
    std::uint8_t edid[256];
    BuildEdid(edid);
    const aura::kernel::gfx::EdidInfo info = aura::kernel::gfx::ParseEdid(edid, sizeof(edid));
    KTEST_ASSERT(info.valid);
    KTEST_EXPECT(aura::kernel::lib::StringView{info.vendor} == aura::kernel::lib::StringView{"DEL"});
    KTEST_EXPECT(aura::kernel::lib::StringView{info.monitor} == aura::kernel::lib::StringView{"AURA TEST"});
    KTEST_EXPECT(info.hdmi);
    KTEST_EXPECT_EQ(info.width_mm, 530u);
    KTEST_ASSERT(info.mode_count >= 2);
    KTEST_EXPECT_EQ(info.modes[0].width, 1920u);
    KTEST_EXPECT(info.modes[0].preferred);
    KTEST_EXPECT_EQ((info.modes[0].refresh + 50u) / 100u, 60u);
    bool hd = false;
    for (std::size_t i = 0; i < info.mode_count; ++i) hd = hd || info.modes[i].width == 1280;
    KTEST_EXPECT(hd);

    edid[127] = static_cast<std::uint8_t>(edid[127] + 1);  // somme fausse
    KTEST_EXPECT_FALSE(aura::kernel::gfx::ParseEdid(edid, sizeof(edid)).valid);
}

REGISTER_TEST(display, analyse_des_reglages, aura::kernel::test::Phase::Userland, 761) {
    VideoMode mode{};
    KTEST_ASSERT(display::ParseMode("1920x1080@59.94", mode));
    KTEST_EXPECT_EQ(mode.width, 1920u);
    KTEST_EXPECT_EQ(mode.refresh, 5994u);
    KTEST_ASSERT(display::ParseMode("1280x720", mode));
    KTEST_EXPECT_EQ(mode.refresh, 0u);
    KTEST_EXPECT_FALSE(display::ParseMode("preferred", mode));
    KTEST_EXPECT_EQ(display::ParseScale("1.25"), 125u);
    KTEST_EXPECT_EQ(display::ParseScale("2"), 200u);
    KTEST_EXPECT_EQ(display::ParseScale("auto"), 0u);
    KTEST_EXPECT(display::ParseRotation("left") == Rotation::Left);
}

REGISTER_TEST(display, etendu_principal_et_position, aura::kernel::test::Phase::Userland, 762) {
    OutputInfo outputs[2] = {Output("HDMI-A-1", ConnectorType::HDMIA, 1280, 720),
                             Output("eDP-1", ConnectorType::EmbeddedDisplayPort, 1280, 800)};
    config::SystemSettings settings{};
    // L'ecran integre est principal ; la sortie HDMI ciblee est a sa gauche.
    config::Assign(settings.display_output, aura::kernel::lib::StringView{"HDMI-A-1"});
    config::Assign(settings.display_position, aura::kernel::lib::StringView{"left"});
    config::Assign(settings.display_scale, aura::kernel::lib::StringView{"1"});
    const display::Plan plan = display::BuildPlan(outputs, 2, settings, 1920u * 1080u);
    KTEST_ASSERT(plan.valid);
    KTEST_EXPECT_EQ(plan.monitor_count, 2u);
    KTEST_EXPECT(aura::kernel::lib::StringView{plan.monitors[plan.primary].name} == aura::kernel::lib::StringView{"eDP-1"});
    KTEST_EXPECT_EQ(plan.monitors[plan.primary].bounds.x, 1280);
    KTEST_EXPECT_EQ(plan.canvas_width, 2560);
    KTEST_EXPECT_EQ(plan.canvas_height, 800);
    KTEST_EXPECT_EQ(plan.configuration.count, 2u);
}

REGISTER_TEST(display, miroir_mode_impose_et_rotation, aura::kernel::test::Phase::Userland, 763) {
    OutputInfo outputs[2] = {Output("Virtual-1", ConnectorType::Virtual, 1280, 800),
                             Output("Virtual-2", ConnectorType::Virtual, 1024, 768)};
    config::SystemSettings settings{};
    config::Assign(settings.display_layout, aura::kernel::lib::StringView{"mirror"});
    display::Plan plan = display::BuildPlan(outputs, 2, settings, 1920u * 1080u);
    KTEST_ASSERT(plan.valid);
    KTEST_EXPECT_EQ(plan.monitor_count, 1u);
    KTEST_EXPECT_EQ(plan.configuration.count, 2u);
    KTEST_EXPECT_EQ(plan.configuration.outputs[1].source_width, plan.canvas_width);

    // Mode impose a la frequence la plus proche, et portrait.
    settings = config::SystemSettings{};
    config::Assign(settings.display_layout, aura::kernel::lib::StringView{"single"});
    config::Assign(settings.display_mode, aura::kernel::lib::StringView{"1280x720@50"});
    config::Assign(settings.display_rotation, aura::kernel::lib::StringView{"right"});
    config::Assign(settings.display_scale, aura::kernel::lib::StringView{"1"});
    plan = display::BuildPlan(outputs, 2, settings, 1920u * 1080u);
    KTEST_ASSERT(plan.valid);
    KTEST_EXPECT_EQ(plan.configuration.count, 1u);
    KTEST_EXPECT_EQ(plan.configuration.outputs[0].mode.refresh, 5000u);
    KTEST_EXPECT_EQ(plan.canvas_width, 720);
    KTEST_EXPECT_EQ(plan.canvas_height, 1280);
}

REGISTER_TEST(display, echelle_auto_et_capacite, aura::kernel::test::Phase::Userland, 764) {
    // 3840 px sur 60 cm : environ 160 ppp, donc 150 %.
    OutputInfo outputs[1] = {Output("DP-1", ConnectorType::DisplayPort, 3840, 2160, 600)};
    config::SystemSettings settings{};
    const display::Plan plan = display::BuildPlan(outputs, 1, settings, 1920u * 1080u);
    KTEST_ASSERT(plan.valid);
    // 3840/1,5 = 2560 depasse la capacite : l'echelle monte jusqu'a tenir.
    KTEST_EXPECT(static_cast<std::size_t>(plan.canvas_width) * static_cast<std::size_t>(plan.canvas_height) <=
                 1920u * 1080u);
    KTEST_EXPECT(plan.monitors[0].scale >= 150u);
}
