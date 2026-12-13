#pragma once

/**
 * @file terminal_view.hpp
 * @brief Le Terminal : journal de lignes colorees, saisie editable, aide.
 *
 * Le shell ne dessine rien. Il produit du texte ; ce widget le range dans un
 * journal de lignes, applique le retour a la ligne et n'affiche que ce qui
 * tient a l'ecran. C'est la separation classique entre un modele de terminal
 * et un emetteur — la meme que celle d'un VT100 et de son programme.
 *
 * ## Texte dynamique
 * Chaque ligne est une `lib::String` accompagnee d'un octet de style par
 * octet de texte : aucune largeur fixe, les lignes longues restent entieres
 * (coupees seulement au-dela de `MAX_LINE_BYTES`). Le journal garde les
 * `MAX_LINES` dernieres lignes.
 *
 * ## Saisie facon interpreteur interactif
 * - edition complete (`EditBuffer`) : fleches, Debut, Fin, Ctrl+fleches,
 *   selection a la souris ou avec Maj, copier, couper, coller ;
 * - coloration syntaxique pendant la frappe et dans l'echo des commandes ;
 * - plusieurs lignes : tant qu'un bloc reste ouvert, Entree ajoute une ligne
 *   indentee automatiquement (invite `....>`), comme l'invite `...` de Python.
 *   Maj+Entree force une nouvelle ligne. Une fermante tapee en debut de ligne
 *   desindente ;
 * - Tab complete (voir shell/completion.hpp), ou indente en debut de ligne ;
 * - Haut/Bas rappellent l'historique partage (runtime::CommandHistory).
 *
 * ## Selection dans tout le terminal
 * Un glisser de souris selectionne le journal (double clic : un mot) ou la
 * saisie. Ctrl+C copie la selection, ou abandonne la saisie s'il n'y en a pas.
 *
 * ## Aide
 * `OpenHelp()` remplace l'affichage par le navigateur d'aide (`HelpBrowser`)
 * jusqu'a Echap ; Entree y insere la commande choisie dans la saisie.
 */

#include <cstdint>

#include "lib/string.hpp"
#include "lib/text.hpp"
#include "lib/vector.hpp"
#include "runtime/shell_state.hpp"
#include "shell/completion.hpp"
#include "ui/edit_buffer.hpp"
#include "ui/help_browser.hpp"
#include "ui/text_style.hpp"
#include "ui/widgets.hpp"

namespace aura::ui {

    class TerminalView final : public Widget {
    public:
        static constexpr std::size_t MAX_LINES = 2000;
        static constexpr std::size_t MAX_LINE_BYTES = 4096;
        static constexpr std::size_t MAX_INPUT = 16384;
        /// Cellule de la police 8x16 integree ; la grille reelle suit la police
        /// monospace du systeme (recalculee a chaque Draw).
        static constexpr std::int32_t DEFAULT_CELL_WIDTH = 8;
        static constexpr std::int32_t DEFAULT_CELL_HEIGHT = 16;
        static constexpr std::int32_t SCROLLBAR = 8;
        static constexpr std::uint64_t DOUBLE_CLICK_MS = 400;

        using SubmitCallback = void (*)(void* context, aura::kernel::lib::StringView line);
        /// Saisie masquee terminee : `cancelled` si Echap.
        using SecretCallback = void (*)(void* context, aura::kernel::lib::StringView secret, bool cancelled);

        TerminalView();

        void SetSubmitCallback(SubmitCallback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void SetSecretCallback(SecretCallback callback, void* context) {
            m_secret_callback = callback;
            m_secret_context = context;
        }
        /// Sources de la completion (noms de la session, fichiers).
        void SetCompletionSources(const shell::CompletionSources& sources) { m_sources = sources; }
        /// Historique rappele par Haut/Bas ; l'historique partage par defaut.
        void SetHistory(runtime::CommandHistory* history) { m_history = history; }

        void SetPrompt(aura::kernel::lib::StringView prompt);
        [[nodiscard]] aura::kernel::lib::StringView Prompt() const { return m_prompt.View(); }

        /**
         * @brief Passe en saisie masquee (mot de passe).
         *
         * Chaque caractere s'affiche `*`, rien n'entre dans l'historique, la
         * ligne n'est pas recopiee dans le journal et son tampon est efface
         * apres envoi. Entree valide, Echap annule.
         */
        void BeginSecret(aura::kernel::lib::StringView prompt);
        [[nodiscard]] bool SecretMode() const { return m_secret; }
        /// Le shell n'attend plus (delai, erreur) : quitte la saisie masquee
        /// sans rien envoyer.
        void AbortSecret();

        // --- Journal ---
        void Write(aura::kernel::lib::StringView text, TextStyle style = TextStyle::Normal);
        void WriteLine(aura::kernel::lib::StringView text, TextStyle style = TextStyle::Normal);
        /// Ecrit du code Aura Shell colore (echo d'une commande).
        void WriteCode(aura::kernel::lib::StringView source);
        void Clear();
        void SetBusy(bool busy) { m_busy = busy; }
        [[nodiscard]] bool Busy() const { return m_busy; }

        /// Retour a la ligne visuel ; le modele conserve les lignes logiques.
        void SetWrap(bool wrap);
        [[nodiscard]] bool Wrap() const { return m_wrap; }

        // --- Saisie ---
        /// Insere du texte a la place de la selection de la saisie (collage).
        void AppendInput(aura::kernel::lib::StringView text);
        [[nodiscard]] aura::kernel::lib::StringView Input() const { return m_input.Text(); }
        [[nodiscard]] EditBuffer& InputBuffer() { return m_input; }

        // --- Aide ---
        void OpenHelp(aura::kernel::lib::StringView query);
        void CloseHelp() { m_help_open = false; }
        [[nodiscard]] bool HelpOpen() const { return m_help_open; }
        [[nodiscard]] HelpBrowser& Help() { return m_help; }

        // --- Defilement : lignes positives vers le haut, colonnes vers la droite ---
        void ScrollBy(std::int32_t lines);
        void ScrollColumnsBy(std::int32_t columns);
        void ScrollToBottom();
        [[nodiscard]] std::uint32_t ScrollOffset() const { return m_scroll; }
        [[nodiscard]] bool HasVerticalScrollbar() const { return !m_vertical_track.Empty(); }
        [[nodiscard]] bool HasHorizontalScrollbar() const { return !m_horizontal_track.Empty(); }

        [[nodiscard]] aura::kernel::lib::StringView Line(std::size_t index) const;
        /// Style de l'octet `offset` de la ligne `index`.
        [[nodiscard]] std::uint8_t StyleAt(std::size_t index, std::size_t offset) const;
        [[nodiscard]] std::size_t LineCount() const { return m_lines.GetSize(); }

        // --- Selection du journal ---
        /// Selectionne de (ligne, octet) a (ligne, octet), bornes incluses/exclues.
        void SelectRange(std::size_t first_line, std::size_t first_offset, std::size_t last_line,
                         std::size_t last_offset);
        void ClearSelection() { m_selection_active = false; }
        [[nodiscard]] bool HasSelection() const;
        /// Texte selectionne (journal ou saisie). @returns `false` sans selection.
        bool CopySelection(aura::kernel::lib::String& destination) const;
        /// Texte complet du journal, pour l'export et « Copier tout ».
        void CopyText(aura::kernel::lib::String& destination) const;

        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        void SetFocus(bool focused) override;

        class Builder : public ::aura::ui::Builder {
        public:
            Builder(TerminalView& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Prompt(aura::kernel::lib::StringView prompt) {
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
        struct LineData {
            aura::kernel::lib::String text{};
            aura::kernel::lib::String styles{};
            std::uint32_t columns = 0;
        };

        /// Position dans le journal : identifiant absolu de ligne + octet.
        struct Mark {
            std::uint64_t line = 0;
            std::size_t offset = 0;
        };

        /// Rangee affichee lors du dernier dessin (pour la souris).
        struct VisibleRow {
            bool input = false;
            std::uint64_t line = 0;     ///< journal : identifiant absolu
            std::size_t start = 0;      ///< premier octet de la rangee
            std::size_t end = 0;        ///< fin (exclue)
            std::int32_t x = 0;         ///< abscisse du premier caractere
            std::int32_t y = 0;
        };

        static constexpr std::size_t MAX_VISIBLE_ROWS = 256;

        // Journal
        [[nodiscard]] LineData& LineAt(std::size_t index);
        [[nodiscard]] const LineData& LineAt(std::size_t index) const;
        void NewLine();
        void AppendToCurrent(aura::kernel::lib::StringView text, const std::uint8_t* styles, std::uint8_t style);
        void ClampScroll();
        [[nodiscard]] std::uint32_t TotalRows(std::int32_t columns) const;
        [[nodiscard]] bool LineIndexOf(std::uint64_t id, std::size_t& index) const;

        // Saisie
        void Submit();
        void FinishSecret(bool cancelled);
        void InsertNewline();
        void HandleTab(bool shift);
        void RecallHistory(bool older);
        void CancelInput();
        void TypeClosing(char closing);
        void EnsureStyles();
        [[nodiscard]] aura::kernel::lib::StringView PromptFor(std::size_t line) const;

        // Souris
        [[nodiscard]] bool HitTest(gfx::Point<std::int32_t> point, VisibleRow& row, std::size_t& offset) const;
        [[nodiscard]] std::size_t OffsetInRow(const VisibleRow& row, std::int32_t x) const;
        void SelectWordInLog(std::uint64_t line, std::size_t offset);
        [[nodiscard]] bool OrderedSelection(Mark& first, Mark& last) const;

        void UpdateScrollFromVertical(gfx::Point<std::int32_t> point);
        void UpdateScrollFromHorizontal(gfx::Point<std::int32_t> point);
        void DrawScrollbars(gfx::Canvas& canvas, const Theme& theme, gfx::Rect<std::int32_t> content,
                            gfx::Rect<std::int32_t> text_area, std::uint32_t total_rows,
                            std::int32_t max_columns);
        void DrawRow(gfx::Canvas& canvas, const Theme& theme, gfx::Rect<std::int32_t> clip, std::int32_t x,
                     std::int32_t y, aura::kernel::lib::StringView text, const std::uint8_t* styles,
                     std::size_t selection_start, std::size_t selection_end);
        void DrawInput(gfx::Canvas& canvas, const Theme& theme, gfx::Rect<std::int32_t> area,
                       std::size_t rows_available);
        [[nodiscard]] std::size_t InputRowCount(std::int32_t columns) const;

        aura::kernel::lib::Vector<LineData> m_lines{};
        std::size_t m_head = 0;           ///< plus ancienne ligne (anneau plein)
        std::uint64_t m_first_id = 0;     ///< identifiant absolu de la ligne 0

        aura::kernel::lib::BasicText<64> m_prompt{};
        aura::kernel::lib::BasicText<64> m_continuation{};
        aura::kernel::lib::BasicText<64> m_saved_prompt{};
        EditBuffer m_input{};
        EditBuffer m_secret_input{};
        aura::kernel::lib::String m_input_styles{};
        std::uint32_t m_styled_revision = 0xFFFFFFFFu;

        runtime::CommandHistory* m_history = nullptr;
        std::size_t m_history_cursor = 0;
        std::uint32_t m_history_generation = 0;
        bool m_recalling = false;
        aura::kernel::lib::String m_draft{};

        shell::CompletionSources m_sources{};
        std::uint32_t m_listed_revision = 0xFFFFFFFFu;

        HelpBrowser m_help{};
        bool m_help_open = false;

        SubmitCallback m_callback = nullptr;
        void* m_context = nullptr;
        SecretCallback m_secret_callback = nullptr;
        void* m_secret_context = nullptr;
        bool m_busy = false;
        bool m_secret = false;
        bool m_wrap = true;

        // Selection du journal
        Mark m_selection_anchor{};
        Mark m_selection_caret{};
        bool m_selection_active = false;
        bool m_dragging_log = false;
        bool m_dragging_input = false;
        std::uint64_t m_last_click_ms = 0;
        gfx::Point<std::int32_t> m_last_click{};

        // Geometrie
        std::int32_t m_cell_width = DEFAULT_CELL_WIDTH;
        std::int32_t m_cell_height = DEFAULT_CELL_HEIGHT;
        std::uint32_t m_scroll = 0;
        std::int32_t m_scroll_x = 0;
        std::uint32_t m_visible_rows = 1;
        std::uint32_t m_total_rows = 1;
        std::int32_t m_visible_columns = 1;
        std::int32_t m_max_columns = 1;
        std::size_t m_input_scroll = 0;
        gfx::Rect<std::int32_t> m_text_area{};
        gfx::Rect<std::int32_t> m_input_area{};
        gfx::Rect<std::int32_t> m_vertical_track{};
        gfx::Rect<std::int32_t> m_horizontal_track{};
        bool m_drag_vertical = false;
        bool m_drag_horizontal = false;
        VisibleRow m_rows[MAX_VISIBLE_ROWS]{};
        std::size_t m_row_count = 0;
    };

} /* namespace aura::ui */
