/**
 * @file main.cpp
 * @brief Parametres systeme, construits avec les builders du module ui.
 */

#include "app/application.hpp"

#include <new>

#include "config/settings.hpp"
#include "core/text.hpp"
#include "ui/layout.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace {

    namespace app = aura::app;
    namespace config = aura::config;
    namespace core = aura::core;
    namespace gfx = aura::gfx;
    namespace ui = aura::ui;

    constexpr std::size_t SETTING_COUNT = 5;

    class SettingsApplication final : public app::Application {
    public:
        explicit SettingsApplication(app::Context& context);
        ~SettingsApplication() override = default;

        void Draw(gfx::Canvas& canvas) override;
        bool OnEvent(const ui::Event& event) override;
        void OnMessage(const kernel::proc::Message& message) override;
        void OnTick(std::uint64_t uptime_ms) override;

    private:
        struct Binding {
            SettingsApplication* application = nullptr;
            std::size_t index = 0;
        };

        static void OnSetting(void* context);
        static void CopyString(char* destination, std::size_t capacity,
                               const char* source);

        void Build();
        void Toggle(std::size_t index);
        void Persist();
        void RefreshTexts();
        void ApplyTheme();
        [[nodiscard]] core::StringView Value(std::size_t index) const;
        [[nodiscard]] const char* LabelFor(std::size_t index) const;

        app::Context& m_context;
        config::SystemSettings m_settings{};
        ui::Theme m_theme = ui::Theme::Dark();
        std::uint64_t m_last_settings = 0;

        ui::Container m_root{ui::Container::Direction::Vertical};
        ui::Label m_title;
        ui::Label m_subtitle;
        ui::Container m_rows[SETTING_COUNT];
        ui::Label m_labels[SETTING_COUNT]{};
        ui::Button m_buttons[SETTING_COUNT]{};
        ui::Label m_status;
        ui::Label m_path;
        Binding m_bindings[SETTING_COUNT]{};
        ui::LayoutHost m_layout;
    };

    void SettingsApplication::CopyString(char* destination, std::size_t capacity,
                                         const char* source) {
        std::size_t index = 0;
        while (source[index] != '\0' && index + 1 < capacity) {
            destination[index] = source[index];
            ++index;
        }
        destination[index] = '\0';
    }

    const char* SettingsApplication::LabelFor(std::size_t index) const {
        static const char* const labels[SETTING_COUNT] = {
            "Theme", "Disposition clavier", "Langue", "Horloge", "Vsync"};
        return index < SETTING_COUNT ? labels[index] : "";
    }

    core::StringView SettingsApplication::Value(std::size_t index) const {
        switch (index) {
        case 0:
            return core::StringView{
                core::StringView{m_settings.theme} == core::StringView{"light"}
                    ? "Clair"
                    : "Sombre"};
        case 1:
            return core::StringView{
                core::StringView{m_settings.keyboard} == core::StringView{"qwerty"}
                    ? "QWERTY"
                    : "AZERTY"};
        case 2:
            return core::StringView{
                core::StringView{m_settings.language} == core::StringView{"en"}
                    ? "English"
                    : "Francais"};
        case 3:
            return core::StringView{m_settings.utc ? "UTC" : "Local UTC+1"};
        default:
            return core::StringView{m_settings.vsync ? "Activee" : "Desactivee"};
        }
    }

    SettingsApplication::SettingsApplication(app::Context& context)
        : m_context(context) {
        (void)config::LoadSettings(m_settings);
        m_theme = ui::Theme::Named(core::StringView{m_settings.theme});
        Build();
        m_layout.SetRoot(m_root);
        m_layout.SetViewport(
            gfx::Rect<std::int32_t>{0, 0, m_context.Width(), m_context.Height()});
        (void)m_layout.Update();
    }

    void SettingsApplication::Build() {
        ui::Container::Builder(m_root, m_theme)
            .Padding(14)
            .Gap(8)
            .Background(m_theme.palette.background)
            .Build();
        ui::Label::Builder(m_title, m_theme)
            .Text("Parametres systeme")
            .Build();
        ui::Label::Builder(m_subtitle, m_theme)
            .Text("Les changements sont appliques a chaud.")
            .Build();
        m_root.Add(m_title);
        m_root.Add(m_subtitle);

        for (std::size_t index = 0; index < SETTING_COUNT; ++index) {
            m_rows[index].SetDirection(ui::Container::Direction::Horizontal);
            m_rows[index].SetGap(8);
            m_rows[index].SetFlex(1);
            m_rows[index].SetBackground(m_theme.palette.surface);
            m_rows[index].SetRadius(8);
            m_rows[index].SetPadding(6);

            ui::Label::Builder(m_labels[index], m_theme)
                .Text(LabelFor(index))
                .Flex(1)
                .Build();
            m_bindings[index] = Binding{this, index};
            ui::Button::Builder(m_buttons[index], m_theme)
                .Text(Value(index))
                .OnActivate(&SettingsApplication::OnSetting, &m_bindings[index])
                .Flex(1)
                .Build();
            m_rows[index].Add(m_labels[index]);
            m_rows[index].Add(m_buttons[index]);
            m_root.Add(m_rows[index]);
        }

        ui::Label::Builder(m_status, m_theme).Text("").Build();
        ui::Label::Builder(m_path, m_theme)
            .Text(config::SETTINGS_PATH)
            .Build();
        m_root.Add(m_status);
        m_root.Add(m_path);
    }

    void SettingsApplication::OnSetting(void* context) {
        auto* binding = static_cast<Binding*>(context);
        if (binding != nullptr && binding->application != nullptr) {
            binding->application->Toggle(binding->index);
        }
    }

    void SettingsApplication::Persist() {
        core::Text error;
        if (config::SaveSettings(m_settings, config::SETTINGS_PATH, &error)) {
            m_status.SetText("enregistre");
        } else {
            m_status.SetText(error.View());
        }
    }

    void SettingsApplication::Toggle(std::size_t index) {
        switch (index) {
        case 0:
            CopyString(m_settings.theme, sizeof(m_settings.theme),
                       core::StringView{m_settings.theme} == core::StringView{"light"}
                           ? "dark"
                           : "light");
            break;
        case 1:
            CopyString(m_settings.keyboard, sizeof(m_settings.keyboard),
                       core::StringView{m_settings.keyboard} == core::StringView{"qwerty"}
                           ? "azerty"
                           : "qwerty");
            break;
        case 2:
            CopyString(m_settings.language, sizeof(m_settings.language),
                       core::StringView{m_settings.language} == core::StringView{"en"}
                           ? "fr"
                           : "en");
            break;
        case 3:
            m_settings.utc = !m_settings.utc;
            break;
        default:
            m_settings.vsync = !m_settings.vsync;
            break;
        }
        Persist();
        ApplyTheme();
        RefreshTexts();
        m_context.Damage();
    }

    void SettingsApplication::RefreshTexts() {
        for (std::size_t index = 0; index < SETTING_COUNT; ++index) {
            m_labels[index].SetText(LabelFor(index));
            m_buttons[index].SetText(Value(index));
        }
        m_root.InvalidateLayout();
        m_layout.Invalidate();
    }

    void SettingsApplication::ApplyTheme() {
        const ui::Theme theme =
            ui::Theme::Named(core::StringView{m_settings.theme});
        if (theme.palette.background == m_theme.palette.background) return;
        m_theme = theme;
        m_root.SetBackground(m_theme.palette.background);
        for (std::size_t index = 0; index < SETTING_COUNT; ++index) {
            m_rows[index].SetBackground(m_theme.palette.surface);
        }
        m_layout.Invalidate();
    }

    void SettingsApplication::Draw(gfx::Canvas& canvas) {
        canvas.Clear(m_theme.palette.background);
        m_layout.SetViewport(
            gfx::Rect<std::int32_t>{0, 0, m_context.Width(), m_context.Height()});
        (void)m_layout.Update();
        m_root.Draw(canvas, m_theme);
    }

    bool SettingsApplication::OnEvent(const ui::Event& event) {
        const bool handled = m_root.OnEvent(event);
        if (handled) m_context.Damage();
        return handled;
    }

    void SettingsApplication::OnMessage(const kernel::proc::Message& message) {
        if (message.kind == kernel::proc::MessageKind::AppEvent) {
            m_context.Resize(static_cast<std::int32_t>(message.a),
                             static_cast<std::int32_t>(message.b));
            m_layout.Invalidate();
            m_context.Damage();
        } else if (message.kind == kernel::proc::MessageKind::AppClose) {
            m_context.RequestClose();
        }
    }

    void SettingsApplication::OnTick(std::uint64_t uptime_ms) {
        if (uptime_ms - m_last_settings < 1000) return;
        m_last_settings = uptime_ms;
        config::SystemSettings latest;
        if (!config::LoadSettings(latest)) return;
        if (core::StringView{latest.theme} ==
                core::StringView{m_settings.theme} &&
            core::StringView{latest.keyboard} ==
                core::StringView{m_settings.keyboard} &&
            core::StringView{latest.language} ==
                core::StringView{m_settings.language} &&
            latest.utc == m_settings.utc && latest.vsync == m_settings.vsync) {
            return;
        }
        m_settings = latest;
        ApplyTheme();
        RefreshTexts();
        m_context.Damage();
    }

    void SettingsMain(app::Context& context) {
        alignas(SettingsApplication) static unsigned char storage[
            sizeof(SettingsApplication)]{};
        auto* application = new (static_cast<void*>(storage))
            SettingsApplication(context);
        app::Run(context, *application);
    }

} /* namespace */

APP_REGISTER(settings) = {
    "settings",
    "Parametres",
    "Theme, clavier, langue, horloge et VSync",
    "",
    &SettingsMain,
};
