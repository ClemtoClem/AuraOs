/**
 * @file main.cpp
 * @brief Application Terminal : shell Aura, copie et parametres d'affichage.
 */

#include "app/application.hpp"

#include <new>

#include "config/settings.hpp"
#include "runtime/clipboard.hpp"
#include "service/protocol.hpp"
#include "ui/factory.hpp"
#include "ui/terminal_view.hpp"

namespace {

    namespace app = aura::app;
    namespace config = aura::config;
    namespace core = aura::core;
    namespace ui = aura::ui;

    class TerminalApplication final : public app::Application {
    public:
        explicit TerminalApplication(app::Context& context)
            : m_context(context), m_ui(m_arena, sizeof(m_arena), ui::Theme::Dark()) {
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
            m_ui.SetTheme(m_theme);
            Build();
        }

        void Draw(aura::gfx::Canvas& canvas) override;
        bool OnEvent(const ui::Event& event) override;
        void OnMessage(const kernel::proc::Message& message) override;
        void OnTick(std::uint64_t uptime_ms) override;

    private:
        static void OnSubmit(void* context, core::StringView line) {
            static_cast<TerminalApplication*>(context)->Submit(line);
        }

        void Build();
        void ApplyTheme();
        void Submit(core::StringView line);
        void CopyAll();
        void Paste();
        void ToggleWrap();
        static void OnCopy(void* context, ui::Widget&);
        static void OnSettings(void* context, ui::Widget&);

        app::Context& m_context;
        ui::TerminalView m_terminal;
        ui::Theme m_theme = ui::Theme::Dark();
        std::uint64_t m_last_theme = 0;
        bool m_settings_open = false;
        alignas(16) unsigned char m_arena[32 * 1024]{};
        ui::Ui m_ui;
        ui::Widget* m_root_widget = nullptr;
        ui::Widget* m_header_widget = nullptr;
        ui::Widget* m_wrap_widget = nullptr;
    };

} /* namespace */

namespace {

    constexpr std::int32_t TOOLBAR_HEIGHT = 34;
    constexpr std::int32_t BUTTON_WIDTH = 104;

} /* namespace */

void TerminalApplication::Build() {
    ui::NodeBuilder root = ui::Box()
                               .Background(m_theme.palette.background)
                               .Ref(m_root_widget);
    root.Add(ui::Row()
                 .Padding(8)
                 .Gap(8)
                 .Background(m_theme.palette.surface)
                 .Ref(m_header_widget)
                 .Children({
                     ui::Text("Terminal").Grow(1),
                     ui::Text("retour ligne : oui")
                         .Ref(m_wrap_widget)
                         .Margin(4),
                     ui::factory::Button("Copier tout")
                         .OnClick(&TerminalApplication::OnCopy, this),
                     ui::factory::Button("Parametres")
                         .OnClick(&TerminalApplication::OnSettings, this),
                 }));
    root.Add(ui::NodeBuilder(m_terminal, m_ui).Grow(1));
    m_ui.Root(root);
}

void TerminalApplication::ApplyTheme() {
    m_ui.SetTheme(m_theme);
    if (m_root_widget != nullptr) m_root_widget->SetBackground(m_theme.palette.background);
    if (m_header_widget != nullptr) m_header_widget->SetBackground(m_theme.palette.surface);
    if (m_root_widget != nullptr) m_root_widget->InvalidateLayout();
}

void TerminalApplication::ToggleWrap() {
    m_terminal.SetWrap(!m_terminal.Wrap());
    if (m_wrap_widget != nullptr) {
        static_cast<ui::Label*>(m_wrap_widget)->SetText(
            m_terminal.Wrap() ? "retour ligne : oui" : "retour ligne : non");
        m_wrap_widget->InvalidateLayout();
    }
    m_context.Damage();
}

void TerminalApplication::OnCopy(void* context, ui::Widget&) {
    static_cast<TerminalApplication*>(context)->CopyAll();
}

void TerminalApplication::OnSettings(void* context, ui::Widget&) {
    auto* application = static_cast<TerminalApplication*>(context);
    application->m_settings_open = !application->m_settings_open;
    application->m_context.Damage();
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
        ApplyTheme();
        m_context.Damage();
    }
}

void TerminalApplication::Draw(aura::gfx::Canvas& canvas) {
    const ui::Theme& theme = m_theme;
    const std::int32_t width = m_context.Width();
    const std::int32_t height = m_context.Height();
    canvas.Clear(theme.palette.background);
    m_ui.Render(canvas);
    if (!m_settings_open) return;
    const std::int32_t header_bottom =
        m_header_widget != nullptr ? m_header_widget->Bounds().Bottom() : 46;
    const aura::gfx::Rect<std::int32_t> panel{width - 260, header_bottom + 8, 244, 64};
    canvas.FillRectBlend(
        aura::gfx::Rect<std::int32_t>{panel.x + 4, panel.y + 4, panel.width,
                                      panel.height},
        theme.palette.shadow);
    canvas.FillRoundedRect(panel, 8, theme.palette.surface);
    canvas.DrawRoundedRect(panel, 8, theme.palette.border);
    canvas.FillRect(
        aura::gfx::Rect<std::int32_t>{panel.x + 12, panel.y + 12, 12, 12},
        m_terminal.Wrap() ? theme.palette.accent : theme.palette.surface_alt);
    canvas.DrawText(panel.x + 32, panel.y + 10, "Retour a la ligne",
                    theme.palette.text);
    canvas.DrawText(panel.x + 12, panel.y + 38, "Cliquer pour basculer",
                    theme.palette.text_dim);
    (void)height;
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
    const std::int32_t header_bottom =
        m_header_widget != nullptr ? m_header_widget->Bounds().Bottom() : 46;
    const aura::gfx::Rect<std::int32_t> panel{width - 260, header_bottom + 8, 244, 64};
    if (m_settings_open && event.type == ui::EventType::MouseDown) {
        if (panel.Contains(event.position)) {
            if (event.position.y < panel.y + 30) ToggleWrap();
            return true;
        }
        m_settings_open = false;
        m_context.Damage();
        return true;
    }

    const bool handled = m_ui.Handle(event);
    if (handled) m_context.Damage();
    return handled;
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
