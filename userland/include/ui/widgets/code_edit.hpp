#pragma once

/**
 * @file code_edit.hpp
 * @brief Widget `CodeEdit` : editeur de code de plusieurs lignes.
 *
 * Edition complete par `EditBuffer` (curseur, selection clavier et souris,
 * presse-papiers, Debut/Fin, PageHaut/PageBas, annuler/retablir), police
 * monospace, numeros de ligne, defilement vertical et horizontal qui suit le
 * curseur. Le langage (voir `code_syntax.hpp`) choisit la coloration, la
 * marque de commentaire et l'indentation automatique.
 *
 * | Touche              | Effet                                            |
 * | ------------------- | ------------------------------------------------ |
 * | Tab / Maj+Tab       | indente / desindente (les lignes de la selection)|
 * | Ctrl + ] / Ctrl + [ | indente / desindente les lignes                  |
 * | Ctrl + /            | commente / decommente les lignes                 |
 * | Ctrl + Z / Y        | annuler / retablir                               |
 *
 * Le dessin ne parcourt que les lignes visibles : le debut de la premiere est
 * retrouve une fois, puis chaque ligne suit la precedente. Le nombre de lignes
 * et la coloration sont recalcules a chaque revision du texte seulement.
 */

#include "lib/string.hpp"
#include "ui/code_syntax.hpp"
#include "ui/edit_buffer.hpp"
#include "ui/widgets/base.hpp"

namespace aura::ui {

    class CodeEdit : public Widget {
    public:
        static constexpr std::size_t MAX_LENGTH = 256 * 1024;

        CodeEdit();
        bool SetText(aura::kernel::lib::StringView text);
        [[nodiscard]] aura::kernel::lib::StringView Text() const { return m_buffer.Text(); }
        [[nodiscard]] bool IsModified() const { return m_modified; }
        void ClearModified() { m_modified = false; }
        void MarkModified() { m_modified = true; }
        void SetReadOnly(bool read_only) { m_buffer.SetReadOnly(read_only); }
        void SetLanguage(aura::kernel::lib::StringView language);
        void SetLanguage(CodeLanguage language);
        [[nodiscard]] CodeLanguage Language() const { return m_language; }
        void SetLineNumbers(bool on) { m_line_numbers = on; }
        [[nodiscard]] bool LineNumbers() const { return m_line_numbers; }
        /// Facteur de taille du texte (1 a 3).
        void SetScale(std::int32_t scale);
        [[nodiscard]] std::int32_t Scale() const { return m_scale; }
        void GotoLine(std::size_t line);
        [[nodiscard]] std::size_t TopLine() const { return m_top_line; }
        [[nodiscard]] EditBuffer& Buffer() { return m_buffer; }
        [[nodiscard]] const EditBuffer& Buffer() const { return m_buffer; }
        /// Ligne et colonne du curseur, a partir de 1 (barre d'etat).
        [[nodiscard]] std::size_t CursorLine() const;
        [[nodiscard]] std::size_t CursorColumn() const;
        [[nodiscard]] std::size_t LineCount() const;

        // --- Commandes du menu Edition (vrai si le texte a change) ---
        bool Undo();
        bool Redo();
        bool Cut();
        void Copy() const { m_buffer.Copy(); }
        bool Paste();
        void SelectAll() { m_buffer.SelectAll(); }
        bool Indent();
        bool Dedent();
        bool Comment();
        bool Uncomment();
        bool ToggleComment();
        /// Insere a la place de la selection (texte filtre comme une frappe).
        bool InsertText(aura::kernel::lib::StringView text);

        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(CodeEdit);

    private:
        [[nodiscard]] std::size_t OffsetAt(gfx::Point<std::int32_t> point) const;
        void EnsureCursorVisible();
        void InsertNewline();
        bool Edited(bool changed);
        void RefreshLines() const;

        EditBuffer m_buffer{};
        aura::kernel::lib::String m_styles{};
        std::uint32_t m_styled_revision = 0xFFFFFFFFu;
        CodeLanguage m_language = CodeLanguage::Text;
        std::int32_t m_scale = 1;
        mutable std::uint32_t m_lines_revision = 0xFFFFFFFFu;
        mutable std::size_t m_line_count = 1;
        bool m_modified = false;
        bool m_line_numbers = true;
        bool m_dragging = false;
        bool m_follow_cursor = false;
        std::size_t m_top_line = 0;
        std::int32_t m_scroll_x = 0;
        std::uint64_t m_last_click_ms = 0;
        // Geometrie du dernier dessin
        std::int32_t m_cell_width = 8;
        std::int32_t m_cell_height = 16;
        std::int32_t m_text_x = 0;
        std::int32_t m_text_y = 0;
        std::size_t m_visible_lines = 1;
        std::int32_t m_visible_columns = 1;
    };

} /* namespace aura::ui */
