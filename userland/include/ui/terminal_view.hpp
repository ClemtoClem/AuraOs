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
        static constexpr std::size_t MAX_LINES = 512;
        static constexpr std::size_t MAX_COLUMNS = 256;
        static constexpr std::int32_t CELL_WIDTH = 8;
        static constexpr std::int32_t CELL_HEIGHT = 16;
        static constexpr std::int32_t SCROLLBAR = 8;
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

        /// Retour a la ligne visuel ; le modele conserve les lignes logiques.
        void SetWrap(bool wrap);
        [[nodiscard]] bool Wrap() const { return m_wrap; }

        /// Ajoute du texte a la ligne de saisie (collage).
        void AppendInput(core::StringView text);

        /// Defilement : lignes positives vers le haut, colonnes vers la droite.
        void ScrollBy(std::int32_t lines);
        void ScrollColumnsBy(std::int32_t columns);
        void ScrollToBottom();
        [[nodiscard]] std::uint32_t ScrollOffset() const { return m_scroll; }
        [[nodiscard]] bool HasVerticalScrollbar() const {
            return !m_vertical_track.Empty();
        }
        [[nodiscard]] bool HasHorizontalScrollbar() const {
            return !m_horizontal_track.Empty();
        }

        [[nodiscard]] core::StringView Line(std::size_t index) const;
        [[nodiscard]] std::size_t LineCount() const { return m_count; }
        [[nodiscard]] const core::BasicText<MAX_INPUT>& Input() const { return m_input; }

        /// Texte complet, pour les tests et l'export.
        void CopyText(core::Text& destination) const;

        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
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
        void ClampScroll();

        [[nodiscard]] std::uint32_t TotalRows(std::int32_t columns) const;
        void UpdateScrollFromVertical(gfx::Point<std::int32_t> point);
        void UpdateScrollFromHorizontal(gfx::Point<std::int32_t> point);
        void DrawScrollbars(gfx::Canvas& canvas, const Theme& theme,
                            gfx::Rect<std::int32_t> content, gfx::Rect<std::int32_t> text_area,
                            std::uint32_t total_rows, std::int32_t max_columns);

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
        bool m_wrap = true;
        std::uint32_t m_scroll = 0;
        std::int32_t m_scroll_x = 0;
        std::uint32_t m_visible_rows = 1;
        std::uint32_t m_total_rows = 1;
        std::int32_t m_visible_columns = 1;
        std::int32_t m_max_columns = 1;
        gfx::Rect<std::int32_t> m_vertical_track{};
        gfx::Rect<std::int32_t> m_horizontal_track{};
        bool m_drag_vertical = false;
        bool m_drag_horizontal = false;
    };

} /* namespace aura::ui */
