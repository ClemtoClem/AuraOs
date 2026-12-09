/**
 * @file main.cpp
 * @brief Parametres systeme construits avec la factory Ui/NodeBuilder.
 */

#include "app/application.hpp"

#include <new>

#include "config/settings.hpp"
#include "core/text.hpp"
#include "ui/factory.hpp"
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

        static void OnSetting(void* context, ui::Widget&);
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

        alignas(16) unsigned char m_arena[32 * 1024]{};
        ui::Ui m_ui;
        ui::Widget* m_rows[SETTING_COUNT]{};
        ui::Widget* m_labels[SETTING_COUNT]{};
        ui::Widget* m_buttons[SETTING_COUNT]{};
        ui::Widget* m_status = nullptr;
        Binding m_bindings[SETTING_COUNT]{};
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
        : m_context(context), m_ui(m_arena, sizeof(m_arena), ui::Theme::Dark()) {
        (void)config::LoadSettings(m_settings);
        m_theme = ui::Theme::Named(core::StringView{m_settings.theme});
        m_ui.SetTheme(m_theme);
        Build();
    }

    void SettingsApplication::Build() {
        ui::NodeBuilder root = ui::Box()
                                   .Padding(14)
                                   .Gap(8)
                                   .Background(m_theme.palette.background);
        root.Add(ui::Text("Parametres systeme").Bold().FontSize(32));
        root.Add(ui::Text("Les changements sont appliques a chaud."));

        for (std::size_t index = 0; index < SETTING_COUNT; ++index) {
            m_bindings[index] = Binding{this, index};
            ui::Widget* row = nullptr;
            ui::Widget* label = nullptr;
            ui::Widget* button = nullptr;
            root.Add(ui::Row()
                         .Gap(8)
                         .Flex(1)
                         .Padding(6)
                         .Radius(8)
                         .Background(m_theme.palette.surface)
                         .Children({
                             ui::Text(LabelFor(index)).Grow(1).Ref(label),
                             ui::factory::Button(Value(index))
                                 .OnClick(&SettingsApplication::OnSetting,
                                          &m_bindings[index])
                                 .Grow(1)
                                 .Ref(button),
                         })
                         .Ref(row));
            m_rows[index] = row;
            m_labels[index] = label;
            m_buttons[index] = button;
        }

        root.Add(ui::Text("").Ref(m_status));
        root.Add(ui::Text(config::SETTINGS_PATH));
        m_ui.Root(root);
    }

    void SettingsApplication::OnSetting(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        if (binding != nullptr && binding->application != nullptr) {
            binding->application->Toggle(binding->index);
        }
    }

    void SettingsApplication::Persist() {
        core::Text error;
        if (config::SaveSettings(m_settings, config::SETTINGS_PATH, &error)) {
            if (m_status != nullptr) {
                static_cast<ui::Label*>(m_status)->SetText("enregistre");
            }
        } else if (m_status != nullptr) {
            static_cast<ui::Label*>(m_status)->SetText(error.View());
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
            if (m_labels[index] != nullptr) {
                static_cast<ui::Label*>(m_labels[index])
                    ->SetText(LabelFor(index));
            }
            if (m_buttons[index] != nullptr) {
                static_cast<ui::Button*>(m_buttons[index])
                    ->SetText(Value(index));
            }
        }
        m_ui.RootWidget().InvalidateLayout();
    }

    void SettingsApplication::ApplyTheme() {
        m_ui.SetTheme(m_theme);
        m_ui.RootWidget().SetBackground(m_theme.palette.background);
        for (std::size_t index = 0; index < SETTING_COUNT; ++index) {
            if (m_rows[index] != nullptr) {
                m_rows[index]->SetBackground(m_theme.palette.surface);
            }
        }
        m_ui.RootWidget().InvalidateLayout();
    }

    void SettingsApplication::Draw(gfx::Canvas& canvas) {
        canvas.Clear(m_theme.palette.background);
        m_ui.Render(canvas);
    }

    bool SettingsApplication::OnEvent(const ui::Event& event) {
        const bool handled = m_ui.Handle(event);
        if (handled) m_context.Damage();
        return handled;
    }

    void SettingsApplication::OnMessage(const kernel::proc::Message& message) {
        if (message.kind == kernel::proc::MessageKind::AppEvent) {
            m_context.Resize(static_cast<std::int32_t>(message.a),
                             static_cast<std::int32_t>(message.b));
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
        m_theme = ui::Theme::Named(core::StringView{m_settings.theme});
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
