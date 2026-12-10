/**
 * @file main.cpp
 * @brief Calculatrice entiere construite avec Ui/NodeBuilder.
 */

#include "app/application.hpp"

#include <new>

#include "config/settings.hpp"
#include "core/text.hpp"
#include "ui/factory.hpp"
#include "ui/layout.hpp"
#include "ui/widgets.hpp"

namespace {

    namespace app = aura::app;
    namespace config = aura::config;
    namespace core = aura::core;
    namespace gfx = aura::gfx;
    namespace ui = aura::ui;

    class CalculatorApplication final : public app::Application {
    public:
        explicit CalculatorApplication(app::Context& context);
        ~CalculatorApplication() override = default;

        void Draw(gfx::Canvas& canvas) override;
        bool OnEvent(const ui::Event& event) override;
        void OnMessage(const kernel::proc::Message& message) override;
        void OnTick(std::uint64_t uptime_ms) override;

    private:
        struct ButtonBinding {
            CalculatorApplication* application = nullptr;
            char code = '\0';
        };

        static void OnButton(void* context, ui::Widget&);
        void Build();
        void AddButton(ui::NodeBuilder& row, char code, const char* label);
        void Press(char code);
        void Apply(char operation);
        void Reset();
        void RefreshDisplay();
        void ApplyTheme();

        app::Context& m_context;
        ui::Theme m_theme = ui::Theme::Dark();
        std::uint64_t m_last_theme = 0;

        alignas(16) unsigned char m_arena[32 * 1024]{};
        ui::Ui m_ui;
        ui::Widget* m_display = nullptr;
        ButtonBinding m_bindings[20]{};
        std::size_t m_binding_count = 0;

        std::int64_t m_accumulator = 0;
        std::int64_t m_current = 0;
        char m_operation = '\0';
        bool m_entering = false;
        bool m_error = false;
        core::BasicText<28> m_text{"0"};
    };

    CalculatorApplication::CalculatorApplication(app::Context& context)
        : m_context(context), m_ui(m_arena, sizeof(m_arena), ui::Theme::Dark()) {
        config::SystemSettings settings;
        (void)config::LoadSettings(settings);
        m_theme = ui::Theme::Named(core::StringView{settings.theme});
        m_ui.SetTheme(m_theme);
        Build();
    }

    void CalculatorApplication::AddButton(ui::NodeBuilder& row, char code,
                                          const char* label) {
        if (m_binding_count >= sizeof(m_bindings) / sizeof(m_bindings[0])) {
            return;
        }
        ButtonBinding& binding = m_bindings[m_binding_count++];
        binding.application = this;
        binding.code = code;
        row.Add(ui::factory::Button(label)
                    .OnClick(&CalculatorApplication::OnButton, &binding)
                    .Grow(1));
    }

    void CalculatorApplication::Build() {
        ui::NodeBuilder root = ui::Box()
                                   .Padding(10)
                                   .Gap(6)
                                   .Background(m_theme.palette.background);
        root.Add(ui::Text(m_text.View()).FontSize(32).Center().Ref(m_display));

        ui::NodeBuilder row1 = ui::Row().Gap(6).Grow(1);
        AddButton(row1, 'C', "C");
        AddButton(row1, '/', "/");
        AddButton(row1, '*', "*");
        AddButton(row1, '-', "-");
        root.Add(row1);

        ui::NodeBuilder row2 = ui::Row().Gap(6).Grow(1);
        AddButton(row2, '7', "7");
        AddButton(row2, '8', "8");
        AddButton(row2, '9', "9");
        AddButton(row2, '+', "+");
        root.Add(row2);

        ui::NodeBuilder row3 = ui::Row().Gap(6).Grow(1);
        AddButton(row3, '4', "4");
        AddButton(row3, '5', "5");
        AddButton(row3, '6', "6");
        AddButton(row3, '=', "=");
        root.Add(row3);

        ui::NodeBuilder row4 = ui::Row().Gap(6).Grow(1);
        AddButton(row4, '1', "1");
        AddButton(row4, '2', "2");
        AddButton(row4, '3', "3");
        AddButton(row4, '%', "%");
        root.Add(row4);

        ui::NodeBuilder row5 = ui::Row().Gap(6).Grow(1);
        AddButton(row5, '0', "0");
        AddButton(row5, 'b', "<-");
        AddButton(row5, '=', "=");
        root.Add(row5);

        m_ui.Root(root);
    }

    void CalculatorApplication::RefreshDisplay() {
        m_text.Clear();
        if (m_error) {
            m_text.Append("erreur");
        } else {
            m_text.AppendSigned(m_entering ? m_current : m_accumulator);
        }
        if (m_display != nullptr) {
            static_cast<ui::Label*>(m_display)->SetText(m_text.View());
            static_cast<ui::Label*>(m_display)->InvalidateLayout();
        }
        m_context.Damage();
    }

    void CalculatorApplication::Reset() {
        m_accumulator = 0;
        m_current = 0;
        m_operation = '\0';
        m_entering = false;
        m_error = false;
        m_text.Assign("0");
        RefreshDisplay();
    }

    void CalculatorApplication::Apply(char operation) {
        if (m_error) {
            return;
        }
        switch (operation) {
        case '+': m_accumulator += m_current; break;
        case '-': m_accumulator -= m_current; break;
        case '*': m_accumulator *= m_current; break;
        case '/':
            if (m_current == 0) {
                m_error = true;
                m_accumulator = 0;
                break;
            }
            m_accumulator /= m_current;
            break;
        case '%':
            if (m_current == 0) {
                m_error = true;
                m_accumulator = 0;
                break;
            }
            m_accumulator %= m_current;
            break;
        default:
            m_accumulator = m_current;
            break;
        }
        m_current = 0;
        m_entering = false;
    }

    void CalculatorApplication::Press(char code) {
        if (code >= '0' && code <= '9') {
            if (m_error) {
                Reset();
            }
            if (!m_entering) {
                m_current = 0;
                m_entering = true;
            }
            m_current = m_current * 10 + (code - '0');
            RefreshDisplay();
            return;
        }
        switch (code) {
        case 'C':
            Reset();
            return;
        case 'b':
            if (m_entering) {
                m_current /= 10;
                if (m_current == 0) {
                    m_entering = false;
                }
                RefreshDisplay();
            }
            return;
        case '=':
            if (m_operation != '\0') {
                Apply(m_operation);
                m_operation = '\0';
            } else {
                m_accumulator = m_entering ? m_current : m_accumulator;
            }
            RefreshDisplay();
            return;
        case '+':
        case '-':
        case '*':
        case '/':
        case '%':
            if (m_operation != '\0' && m_entering) {
                Apply(m_operation);
            } else if (m_operation == '\0') {
                m_accumulator = m_entering ? m_current : m_accumulator;
            }
            m_operation = code;
            m_entering = false;
            RefreshDisplay();
            return;
        default:
            return;
        }
    }

    void CalculatorApplication::OnButton(void* context, ui::Widget&) {
        auto* binding = static_cast<ButtonBinding*>(context);
        if (binding != nullptr && binding->application != nullptr) {
            binding->application->Press(binding->code);
        }
    }

    void CalculatorApplication::Draw(gfx::Canvas& canvas) {
        canvas.Clear(m_theme.palette.background);
        m_ui.Render(canvas);
    }

    bool CalculatorApplication::OnEvent(const ui::Event& event) {
        if (event.type == ui::EventType::KeyDown) {
            char code = static_cast<char>(event.codepoint);
            if (code == '\r' || code == '\n') code = '=';
            if (code == 8) code = 'b';
            if ((code >= '0' && code <= '9') || code == '+' || code == '-' ||
                code == '*' || code == '/' || code == '%' || code == '=' ||
                (code >= 'A' && code <= 'Z')) {
                Press(code);
                return true;
            }
        }
        const bool handled = m_ui.Handle(event);
        if (handled) {
            m_context.Damage();
        }
        return handled;
    }

    void CalculatorApplication::OnMessage(const kernel::proc::Message& message) {
        if (message.kind == kernel::proc::MessageKind::AppEvent) {
            m_context.Resize(static_cast<std::int32_t>(message.a),
                             static_cast<std::int32_t>(message.b));
            m_context.Damage();
        } else if (message.kind == kernel::proc::MessageKind::AppClose) {
            m_context.RequestClose();
        }
    }

    void CalculatorApplication::ApplyTheme() {
        config::SystemSettings settings;
        if (!config::LoadSettings(settings)) {
            return;
        }
        const ui::Theme theme = ui::Theme::Named(core::StringView{settings.theme});
        if (theme.palette.background != m_theme.palette.background) {
            m_theme = theme;
            m_ui.SetTheme(m_theme);
            m_ui.RootWidget().SetBackground(m_theme.palette.background);
            m_ui.RootWidget().InvalidateLayout();
            m_context.Damage();
        }
    }

    void CalculatorApplication::OnTick(std::uint64_t uptime_ms) {
        if (uptime_ms - m_last_theme < 1000) {
            return;
        }
        m_last_theme = uptime_ms;
        ApplyTheme();
    }

    void CalculatorMain(app::Context& context) {
        alignas(CalculatorApplication) static unsigned char storage[
            sizeof(CalculatorApplication)]{};
        auto* application = new (static_cast<void*>(storage))
            CalculatorApplication(context);
        app::Run(context, *application);
    }

} /* namespace */

APP_REGISTER(calculator) = {
    "calculator",
    "Calculatrice",
    "Calculatrice entiere avec les quatre operations et le modulo",
    "",
    &CalculatorMain,
};
