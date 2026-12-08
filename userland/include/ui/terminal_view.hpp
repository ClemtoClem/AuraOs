#pragma once

/**
 * @file terminal_view.hpp
 * @brief Le Terminal : un modele de lignes et son rendu.
 *
 * Le shell ne dessine rien. Il produit du texte ; ce widget le range dans une
 * grille de caracteres, applique le retour a la ligne et n'affiche que les
 * dernieres lignes visibles. C'est la separation classique entre un modele de
 * terminal et un emetteur — la meme que celle d'un VT100 et de son programme.
 */

#include <cstdint>

#include "core/text.hpp"
#include "ui/widgets.hpp"

namespace aura::ui {

    class TerminalView final : public Widget {
    public:
        static constexpr std::size_t MAX_LINES = 256;
        static constexpr std::size_t MAX_COLUMNS = 100;
        static constexpr std::size_t MAX_INPUT = 192;
        static constexpr std::size_t MAX_HISTORY = 16;

        using SubmitCallback = void (*)(void* context, core::StringView line);

        TerminalView();

        void SetSubmitCallback(SubmitCallback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }

        void SetPrompt(core::StringView prompt) { m_prompt.Assign(prompt); }
        [[nodiscard]] core::StringView Prompt() const { return m_prompt.View(); }

        void Write(core::StringView text);
        void WriteLine(core::StringView text);
        void Clear();
        void SetBusy(bool busy) { m_busy = busy; }
        [[nodiscard]] bool Busy() const { return m_busy; }

        [[nodiscard]] core::StringView Line(std::size_t index) const;
        [[nodiscard]] std::size_t LineCount() const { return m_count; }
        [[nodiscard]] const core::BasicText<MAX_INPUT>& Input() const { return m_input; }

        /// Texte complet, pour les tests et l'export.
        void CopyText(core::Text& destination) const;

        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size Measure(gfx::Size available) const override;
        void SetFocus(bool focused) override;

        class Builder : public ::aura::ui::Builder {
        public:
            Builder(TerminalView& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Prompt(core::StringView prompt) {
                m_self.SetPrompt(prompt);
                return *this;
            }
            Builder& Submit(TerminalView::SubmitCallback callback, void* context) {
                m_self.SetSubmitCallback(callback, context);
                return *this;
            }
        private:
            TerminalView& m_self;
        };

    private:
        void NewLine();
        void EnsureLine();
        char* CurrentLine();
        void SetCurrentLength(std::size_t length);
        void EchoCurrentInput();
        void Submit();

        char m_lines[MAX_LINES][MAX_COLUMNS + 1]{};
        std::uint16_t m_lengths[MAX_LINES]{};
        std::size_t m_head = 0;
        std::size_t m_count = 0;

        core::BasicText<32> m_prompt{};
        core::BasicText<MAX_INPUT> m_input{};
        core::BasicText<MAX_INPUT> m_history[MAX_HISTORY]{};
        std::size_t m_history_count = 0;
        std::size_t m_history_cursor = 0;

        SubmitCallback m_callback = nullptr;
        void* m_context = nullptr;
        bool m_busy = false;
        bool m_cursor_visible = true;
    };

} /* namespace aura::ui */
