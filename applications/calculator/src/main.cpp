/**
 * @file main.cpp
 * @brief Calculatrice entiere.
 *
 * Bureau : afficheur, pave numerique et historique cote a cote. Mobile :
 * afficheur et pave plein ecran, touches plus hautes. Le clavier fonctionne
 * partout : chiffres et operateurs arrivent comme texte, Entree/Retour
 * arriere/Echap comme touches.
 */

#include "app/widget_application.hpp"

#include "lib/text.hpp"

namespace {

    namespace app = aura::app;
    namespace ui = aura::ui;

    constexpr std::size_t HISTORY = 8;
    constexpr std::size_t KEY_COUNT = 20;

    struct KeySpec {
        char code;
        const char* label;
        bool accent;
    };

    constexpr KeySpec KEYS[KEY_COUNT] = {
        {'C', "C", false}, {'b', "<-", false}, {'%', "mod", false}, {'/', "/", true},
        {'7', "7", false}, {'8', "8", false},  {'9', "9", false},   {'*', "x", true},
        {'4', "4", false}, {'5', "5", false},  {'6', "6", false},   {'-', "-", true},
        {'1', "1", false}, {'2', "2", false},  {'3', "3", false},   {'+', "+", true},
        {'n', "+/-", false}, {'0', "0", false}, {'z', "00", false}, {'=', "=", true},
    };

    class CalculatorApplication final : public app::WidgetApp<64 * 1024> {
    public:
        explicit CalculatorApplication(app::Context& context) : WidgetApp(context) {}

    protected:
        void Build(ui::NodeBuilder& root) override;
        bool OnShortcut(const ui::Event& event) override;
        bool OnEvent(const ui::Event& event) override;

    private:
        struct Binding {
            CalculatorApplication* application = nullptr;
            char code = '\0';
        };

        static void OnKey(void* context, ui::Widget&);
        void Press(char code);
        void Apply(char operation);
        void Reset();
        void Remember(std::int64_t left, char operation, std::int64_t right, std::int64_t result);
        void Refresh();
        [[nodiscard]] static char Symbol(char operation);

        Binding m_bindings[KEY_COUNT]{};
        ui::Widget* m_display = nullptr;
        ui::Widget* m_expression = nullptr;
        ui::Widget* m_history_labels[HISTORY]{};

        std::int64_t m_accumulator = 0;
        std::int64_t m_current = 0;
        char m_operation = '\0';
        bool m_entering = false;
        bool m_error = false;
        aura::kernel::lib::BasicText<48> m_history[HISTORY]{};
        std::size_t m_history_count = 0;
    };

    char CalculatorApplication::Symbol(char operation) {
        switch (operation) {
        case '*': return 'x';
        case '%': return '%';
        default: return operation;
        }
    }

    void CalculatorApplication::Build(ui::NodeBuilder& root) {
        root.Padding(Compact() ? 8 : 12).Gap(Compact() ? 8 : 12);

        ui::NodeBuilder calculator = ui::Column().Gap(8).Grow(1);
        calculator.Add(Card()
                           .Gap(2)
                           .Background(m_theme.palette.background_alt)
                           .Children({
                               Caption("").Ref(m_expression),
                               ui::factory::Text("0").FontSize(48).Ref(m_display),
                           }));
        for (std::size_t row = 0; row < 5; ++row) {
            ui::NodeBuilder line = ui::Row().Gap(Compact() ? 6 : 8).Grow(1);
            for (std::size_t column = 0; column < 4; ++column) {
                const std::size_t index = row * 4 + column;
                m_bindings[index] = Binding{this, KEYS[index].code};
                ui::NodeBuilder key = ui::factory::Button(KEYS[index].label,
                                                          &CalculatorApplication::OnKey,
                                                          &m_bindings[index])
                                          .Grow(1)
                                          .Radius(10);
                if (KEYS[index].accent) key.Primary();
                line.Add(key);
            }
            calculator.Add(line);
        }

        if (Compact()) {
            root.Add(calculator);
        } else {
            ui::NodeBuilder history = Card().Width(240).Children({Title("Historique")});
            for (std::size_t index = 0; index < HISTORY; ++index) {
                history.Add(Caption("").Ref(m_history_labels[index]));
            }
            history.Add(Fill());
            root.Add(ui::Row().Gap(12).Grow(1).Children({calculator, history}));
        }
        Refresh();
    }

    void CalculatorApplication::Refresh() {
        aura::kernel::lib::BasicText<48> text;
        if (m_error) {
            text.Append("Erreur");
        } else {
            text.AppendSigned(m_entering ? m_current : m_accumulator);
        }
        SetLabel(m_display, text.View());

        aura::kernel::lib::BasicText<48> expression;
        if (m_operation != '\0') {
            expression.AppendSigned(m_accumulator);
            expression.Append(' ');
            expression.Append(Symbol(m_operation));
        }
        SetLabel(m_expression, expression.View());

        for (std::size_t index = 0; index < HISTORY; ++index) {
            SetLabel(m_history_labels[index],
                     index < m_history_count ? m_history[index].View() : aura::kernel::lib::StringView{});
        }
        Damage();
    }

    void CalculatorApplication::Remember(std::int64_t left, char operation, std::int64_t right,
                                         std::int64_t result) {
        for (std::size_t index = HISTORY - 1; index > 0; --index) {
            m_history[index].Assign(m_history[index - 1].View());
        }
        aura::kernel::lib::BasicText<48>& line = m_history[0];
        line.Clear();
        line.AppendSigned(left);
        line.Append(' ');
        line.Append(Symbol(operation));
        line.Append(' ');
        line.AppendSigned(right);
        line.Append(" = ");
        if (m_error) {
            line.Append("erreur");
        } else {
            line.AppendSigned(result);
        }
        if (m_history_count < HISTORY) ++m_history_count;
    }

    void CalculatorApplication::Reset() {
        m_accumulator = 0;
        m_current = 0;
        m_operation = '\0';
        m_entering = false;
        m_error = false;
    }

    void CalculatorApplication::Apply(char operation) {
        if (m_error) return;
        const std::int64_t left = m_accumulator;
        const std::int64_t right = m_current;
        switch (operation) {
        case '+': m_accumulator += m_current; break;
        case '-': m_accumulator -= m_current; break;
        case '*': m_accumulator *= m_current; break;
        case '/':
        case '%':
            if (m_current == 0) {
                m_error = true;
                m_accumulator = 0;
                break;
            }
            m_accumulator = operation == '/' ? m_accumulator / m_current
                                             : m_accumulator % m_current;
            break;
        default:
            m_accumulator = m_current;
            break;
        }
        if (operation != '\0') Remember(left, operation, right, m_accumulator);
        m_current = 0;
        m_entering = false;
    }

    void CalculatorApplication::Press(char code) {
        if (code >= '0' && code <= '9') {
            if (m_error) Reset();
            if (!m_entering) {
                m_current = 0;
                m_entering = true;
            }
            if (m_current < 100000000000000000) m_current = m_current * 10 + (code - '0');
        } else {
            switch (code) {
            case 'z':
                Press('0');
                Press('0');
                return;
            case 'C':
                Reset();
                break;
            case 'b':
                if (m_entering) {
                    m_current /= 10;
                    if (m_current == 0) m_entering = false;
                }
                break;
            case 'n':
                if (m_entering) {
                    m_current = -m_current;
                } else {
                    m_accumulator = -m_accumulator;
                }
                break;
            case '=':
                if (m_operation != '\0') {
                    if (!m_entering) m_current = m_accumulator;
                    Apply(m_operation);
                    m_operation = '\0';
                } else if (m_entering) {
                    m_accumulator = m_current;
                    m_entering = false;
                }
                break;
            case '+':
            case '-':
            case '*':
            case '/':
            case '%':
                if (m_operation != '\0' && m_entering) {
                    Apply(m_operation);
                } else if (m_operation == '\0' && m_entering) {
                    m_accumulator = m_current;
                }
                m_operation = code;
                m_entering = false;
                break;
            default:
                return;
            }
        }
        Refresh();
    }

    void CalculatorApplication::OnKey(void* context, ui::Widget&) {
        auto* binding = static_cast<Binding*>(context);
        if (binding != nullptr && binding->application != nullptr) {
            binding->application->Press(binding->code);
        }
    }

    bool CalculatorApplication::OnShortcut(const ui::Event& event) {
        switch (static_cast<ui::Key>(event.key)) {
        case ui::Key::Enter: Press('='); return true;
        case ui::Key::Backspace: Press('b'); return true;
        case ui::Key::Escape:
        case ui::Key::Delete: Press('C'); return true;
        default: return false;
        }
    }

    bool CalculatorApplication::OnEvent(const ui::Event& event) {
        if (event.type == ui::EventType::Text) {
            const auto code = static_cast<char>(event.codepoint);
            if ((code >= '0' && code <= '9') || code == '+' || code == '-' || code == '*' ||
                code == '/' || code == '%' || code == '=') {
                Press(code);
                return true;
            }
            if (code == 'x' || code == 'X') {
                Press('*');
                return true;
            }
            return false;
        }
        return WidgetApplication::OnEvent(event);
    }

} /* namespace */

AURA_APPLICATION(calculator, "Calculatrice",
                 "Calculatrice entiere avec historique et modulo", "", CalculatorApplication);
