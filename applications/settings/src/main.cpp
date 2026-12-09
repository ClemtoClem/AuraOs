/**
 * @file main.cpp
 * @brief Parametres systeme : theme, clavier, langue et horloge.
 */

#include "app/application.hpp"

#include <new>

#include "config/settings.hpp"
#include "core/text.hpp"
#include "ui/theme.hpp"

namespace {

    namespace app = aura::app;
    namespace config = aura::config;
    namespace core = aura::core;
    namespace gfx = aura::gfx;
    namespace ui = aura::ui;

    constexpr std::int32_t HEADER = 42;
    constexpr std::int32_t ROW_HEIGHT = 46;

    class SettingsApplication final : public app::Application {
    public:
        explicit SettingsApplication(app::Context& context) : m_context(context) {
            (void)config::LoadSettings(m_settings);
        }
        ~SettingsApplication() override = default;

        void Draw(gfx::Canvas& canvas) override;
        bool OnEvent(const ui::Event& event) override;
        void OnMessage(const kernel::proc::Message& message) override;

    private:
        void Toggle(std::size_t index);
        void Persist();
        [[nodiscard]] core::StringView Value(std::size_t index) const;

        app::Context& m_context;
        config::SystemSettings m_settings{};
        core::BasicText<96> m_status{};
    };

    void CopyString(char* destination, std::size_t capacity, const char* source) {
        std::size_t index = 0;
        while (source[index] != '\0' && index + 1 < capacity) {
            destination[index] = source[index];
            ++index;
        }
        destination[index] = '\0';
    }

    [[nodiscard]] const char* ThemeValue(const config::SystemSettings& settings) {
        return core::StringView{settings.theme} == core::StringView{"light"}
                   ? "Clair"
                   : "Sombre";
    }

    [[nodiscard]] const char* KeyboardValue(const config::SystemSettings& settings) {
        return core::StringView{settings.keyboard} == core::StringView{"qwerty"}
                   ? "QWERTY"
                   : "AZERTY";
    }

    [[nodiscard]] const char* LanguageValue(const config::SystemSettings& settings) {
        return core::StringView{settings.language} == core::StringView{"en"}
                   ? "English"
                   : "Francais";
    }

    [[nodiscard]] const char* ClockValue(const config::SystemSettings& settings) {
        return settings.utc ? "UTC" : "Local UTC+1";
    }

} /* namespace */

core::StringView SettingsApplication::Value(std::size_t index) const {
    switch (index) {
    case 0: return core::StringView{ThemeValue(m_settings)};
    case 1: return core::StringView{KeyboardValue(m_settings)};
    case 2: return core::StringView{LanguageValue(m_settings)};
    case 3: return core::StringView{ClockValue(m_settings)};
    default:
        return core::StringView{m_settings.vsync ? "Activee" : "Desactivee"};
    }
}

void SettingsApplication::Persist() {
    core::Text error;
    if (config::SaveSettings(m_settings, config::SETTINGS_PATH, &error)) {
        m_status.Assign("enregistre");
    } else {
        m_status.Assign(error.View());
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
    m_context.Damage();
}

void SettingsApplication::Draw(gfx::Canvas& canvas) {
    const ui::Theme theme = ui::Theme::Named(core::StringView{m_settings.theme});
    const std::int32_t width = m_context.Width();
    const std::int32_t height = m_context.Height();
    canvas.Clear(theme.palette.background);
    canvas.FillRect(gfx::Rect<std::int32_t>{0, 0, width, HEADER}, theme.palette.surface);
    canvas.FillRect(gfx::Rect<std::int32_t>{0, HEADER - 1, width, 1}, theme.palette.border);
    canvas.DrawText(14, 12, "Parametres systeme", theme.palette.text);
    canvas.DrawText(14, HEADER + 8, "Les changements sont appliques a chaud.",
                    theme.palette.text_dim);

    const char* labels[] = {"Theme", "Disposition clavier", "Langue",
                            "Horloge", "Vsync"};
    std::int32_t y = HEADER + 34;
    for (std::size_t index = 0; index < 5; ++index) {
        const gfx::Rect<std::int32_t> row{14, y, width - 28, ROW_HEIGHT - 6};
        canvas.FillRoundedRect(row, 8, theme.palette.surface);
        canvas.DrawRoundedRect(row, 8, theme.palette.border);
        canvas.DrawText(row.x + 14, row.y + 11, labels[index],
                        theme.palette.text);
        const gfx::Rect<std::int32_t> value{row.Right() - 156, row.y + 6, 142, 28};
        canvas.FillRoundedRect(value, 6, theme.palette.selection);
        const core::StringView text = Value(index);
        const std::int32_t text_width = gfx::Canvas::TextWidth(text);
        canvas.DrawText(value.x + (value.width - text_width) / 2,
                        value.y + 6, text, theme.palette.text);
        y += ROW_HEIGHT;
    }

    if (!m_status.Empty()) {
        canvas.DrawText(16, height - 24, m_status.View(), theme.palette.success);
    }
    canvas.DrawText(16, height - 42, config::SETTINGS_PATH,
                    theme.palette.text_dim);
}

bool SettingsApplication::OnEvent(const ui::Event& event) {
    if (event.type != ui::EventType::MouseDown) return false;
    std::int32_t y = HEADER + 34;
    for (std::size_t index = 0; index < 5; ++index) {
        const gfx::Rect<std::int32_t> row{14, y, m_context.Width() - 28, ROW_HEIGHT - 6};
        if (row.Contains(event.position)) {
            Toggle(index);
            return true;
        }
        y += ROW_HEIGHT;
    }
    return false;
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

namespace {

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
    "Theme, clavier, langue et horloge",
    "",
    &SettingsMain,
};
