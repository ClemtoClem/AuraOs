/**
 * @file main.cpp
 * @brief Application Terminal : shell Aura, copie et parametres d'affichage.
 */

#include "app/application.hpp"

#include <new>

#include "config/settings.hpp"
#include "runtime/clipboard.hpp"
#include "service/protocol.hpp"
#include "ui/terminal_view.hpp"

namespace {

    namespace app = aura::app;
    namespace config = aura::config;
    namespace core = aura::core;
    namespace ui = aura::ui;

    class TerminalApplication final : public app::Application {
    public:
        explicit TerminalApplication(app::Context& context) : m_context(context) {
            m_terminal.SetPrompt("aura> ");
            m_terminal.SetSubmitCallback(&TerminalApplication::OnSubmit, this);
            m_terminal.SetWrap(true);
            m_terminal.WriteLine("AuraOS 0.2 - terminal applicatif");
            m_terminal.WriteLine("Tapez help() pour la liste des commandes.");
            m_terminal.WriteLine("Ctrl+Maj+C copie tout, Ctrl+Maj+V colle.");
            m_terminal.WriteLine("");
            m_terminal.SetFocus(true);
            config::SystemSettings settings;
            (void)config::LoadSettings(settings);
            m_theme = ui::Theme::Named(core::StringView{settings.theme});
        }

        void Draw(aura::gfx::Canvas& canvas) override;
        bool OnEvent(const ui::Event& event) override;
        void OnMessage(const kernel::proc::Message& message) override;
        void OnTick(std::uint64_t uptime_ms) override;

    private:
        static void OnSubmit(void* context, core::StringView line) {
            static_cast<TerminalApplication*>(context)->Submit(line);
        }

        void Submit(core::StringView line);
        void CopyAll();
        void Paste();
        [[nodiscard]] aura::gfx::Rect<std::int32_t> TerminalBounds() const;

        app::Context& m_context;
        ui::TerminalView m_terminal;
        ui::Theme m_theme = ui::Theme::Dark();
        std::uint64_t m_last_theme = 0;
        bool m_settings_open = false;
    };

} /* namespace */

namespace {

    constexpr std::int32_t TOOLBAR_HEIGHT = 34;
    constexpr std::int32_t BUTTON_WIDTH = 104;

} /* namespace */

aura::gfx::Rect<std::int32_t> TerminalApplication::TerminalBounds() const {
    const std::int32_t width = m_context.Width();
    const std::int32_t height = m_context.Height() > TOOLBAR_HEIGHT
                                    ? m_context.Height() - TOOLBAR_HEIGHT
                                    : 1;
    return aura::gfx::Rect<std::int32_t>{0, TOOLBAR_HEIGHT, width, height};
}

void TerminalApplication::Submit(core::StringView line) {
    core::BasicText<256> command;
    command.Assign(line);
    kernel::proc::Message message;
    message.kind = kernel::proc::MessageKind::Command;
    message.SetText(command.CStr());
    if (!m_context.SendShell(message)) {
        m_terminal.WriteLine("");
        m_terminal.WriteLine("terminal : shell indisponible");
        return;
    }
    m_terminal.SetBusy(true);
    m_context.Damage();
}

void TerminalApplication::CopyAll() {
    core::Text text;
    m_terminal.CopyText(text);
    aura::runtime::Clipboard::Shared().Set(text.View());
}

void TerminalApplication::Paste() {
    const core::StringView text = aura::runtime::Clipboard::Shared().Get();
    if (!text.Empty()) m_terminal.AppendInput(text);
}

void TerminalApplication::OnTick(std::uint64_t uptime_ms) {
    if (uptime_ms - m_last_theme < 1000) return;
    m_last_theme = uptime_ms;
    config::SystemSettings settings;
    if (!config::LoadSettings(settings)) return;
    const ui::Theme theme =
        ui::Theme::Named(core::StringView{settings.theme});
    if (theme.palette.background != m_theme.palette.background) {
        m_theme = theme;
        m_context.Damage();
    }
}

void TerminalApplication::Draw(aura::gfx::Canvas& canvas) {
    const ui::Theme& theme = m_theme;
    const std::int32_t width = m_context.Width();
    const std::int32_t height = m_context.Height();

    canvas.FillRect(aura::gfx::Rect<std::int32_t>{0, 0, width, height}, theme.palette.background);
    canvas.FillRect(aura::gfx::Rect<std::int32_t>{0, 0, width, TOOLBAR_HEIGHT}, theme.palette.surface);
    canvas.FillRect(aura::gfx::Rect<std::int32_t>{0, TOOLBAR_HEIGHT - 1, width, 1},
                    theme.palette.border);
    canvas.DrawText(12, 9, "Terminal", theme.palette.text);
    core::BasicText<48> wrap_state;
    wrap_state.Append("retour ligne : ");
    wrap_state.Append(m_terminal.Wrap() ? "oui" : "non");
    canvas.DrawText(120, 9, wrap_state.View(), theme.palette.text_dim);

    const aura::gfx::Rect<std::int32_t> copy_button{width - 2 * BUTTON_WIDTH - 16, 5, BUTTON_WIDTH, 24};
    const aura::gfx::Rect<std::int32_t> settings_button{width - BUTTON_WIDTH - 8, 5, BUTTON_WIDTH, 24};
    canvas.FillRoundedRect(copy_button, 5, theme.palette.surface_alt);
    canvas.DrawText(copy_button.x + 12, copy_button.y + 5, "Copier tout",
                    theme.palette.text);
    canvas.FillRoundedRect(settings_button, 5,
                           m_settings_open ? theme.palette.selection
                                           : theme.palette.surface_alt);
    canvas.DrawText(settings_button.x + 12, settings_button.y + 5, "Parametres",
                    theme.palette.text);

    m_terminal.Arrange(TerminalBounds());
    m_terminal.Draw(canvas, theme);

    if (m_settings_open) {
        const aura::gfx::Rect<std::int32_t> panel{width - 260, TOOLBAR_HEIGHT + 8, 244, 64};
        canvas.FillRectBlend(aura::gfx::Rect<std::int32_t>{panel.x + 4, panel.y + 4, panel.width,
                                              panel.height},
                             theme.palette.shadow);
        canvas.FillRoundedRect(panel, 8, theme.palette.surface);
        canvas.DrawRoundedRect(panel, 8, theme.palette.border);
        canvas.FillRect(aura::gfx::Rect<std::int32_t>{panel.x + 12, panel.y + 12, 12, 12},
                        m_terminal.Wrap() ? theme.palette.accent
                                          : theme.palette.surface_alt);
        canvas.DrawText(panel.x + 32, panel.y + 10, "Retour a la ligne",
                        theme.palette.text);
        canvas.DrawText(panel.x + 12, panel.y + 38, "Cliquer pour basculer",
                        theme.palette.text_dim);
    }
}

bool TerminalApplication::OnEvent(const ui::Event& event) {
    if (event.type == ui::EventType::KeyDown && event.control && event.shift) {
        if (event.codepoint == 'C' || event.codepoint == 'c') {
            CopyAll();
            return true;
        }
        if (event.codepoint == 'V' || event.codepoint == 'v') {
            Paste();
            return true;
        }
    }

    const std::int32_t width = m_context.Width();
    const aura::gfx::Rect<std::int32_t> copy_button{width - 2 * BUTTON_WIDTH - 16, 5, BUTTON_WIDTH, 24};
    const aura::gfx::Rect<std::int32_t> settings_button{width - BUTTON_WIDTH - 8, 5, BUTTON_WIDTH,
                                          24};
    const aura::gfx::Rect<std::int32_t> panel{width - 260, TOOLBAR_HEIGHT + 8, 244, 64};

    if (event.type == ui::EventType::MouseDown) {
        if (copy_button.Contains(event.position)) {
            CopyAll();
            return true;
        }
        if (settings_button.Contains(event.position)) {
            m_settings_open = !m_settings_open;
            m_context.Damage();
            return true;
        }
        if (m_settings_open && panel.Contains(event.position)) {
            if (event.position.y < panel.y + 30) {
                m_terminal.SetWrap(!m_terminal.Wrap());
                m_context.Damage();
            }
            return true;
        }
        if (m_settings_open) {
            m_settings_open = false;
            m_context.Damage();
        }
    }

    const bool pointer_event =
        event.type == ui::EventType::MouseMove ||
        event.type == ui::EventType::MouseDown ||
        event.type == ui::EventType::MouseUp ||
        event.type == ui::EventType::Wheel;
    if (!pointer_event || event.position.y >= TOOLBAR_HEIGHT) {
        if (m_terminal.OnEvent(event)) {
            m_context.Damage();
            return true;
        }
    }
    return false;
}

void TerminalApplication::OnMessage(const kernel::proc::Message& message) {
    if (message.kind == kernel::proc::MessageKind::AppEvent) {
        m_context.Resize(static_cast<std::int32_t>(message.a),
                         static_cast<std::int32_t>(message.b));
        m_context.Damage();
    } else if (message.kind == kernel::proc::MessageKind::Response) {
        if ((message.b & aura::service::SHELL_CLEAR) != 0) {
            m_terminal.Clear();
        }
        m_terminal.Write(core::StringView{message.text});
        if ((message.b & aura::service::SHELL_FINAL) != 0) {
            m_terminal.SetBusy(false);
            m_terminal.WriteLine("");
        }
        m_context.Damage();
    } else if (message.kind == kernel::proc::MessageKind::AppClose) {
        m_context.RequestClose();
    }
}

namespace {

    void TerminalMain(app::Context& context) {
        alignas(TerminalApplication) static unsigned char storage[
            sizeof(TerminalApplication)]{};
        auto* application = new (static_cast<void*>(storage)) TerminalApplication(context);
        app::Run(context, *application);
    }

} /* namespace */

APP_REGISTER(terminal) = {
    "terminal",
    "Terminal",
    "Terminal Aura : shell, copie, retour a la ligne",
    "",
    &TerminalMain,
};
