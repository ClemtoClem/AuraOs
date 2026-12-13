#include "ui/widgets/code_edit.hpp"

#include "kernel/memory.hpp"
#include "shell/highlight.hpp"
#include "ui/code_syntax.hpp"
#include "sys/abi.hpp"
#include "ui/text_style.hpp"
#include "ui/widgets.hpp"

namespace aura::ui {

namespace {

    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;

    constexpr std::int32_t PADDING = 6;
    constexpr std::uint64_t DOUBLE_CLICK_MS = 400;

    [[nodiscard]] bool IsContinuation(char character) {
        return (static_cast<unsigned char>(character) & 0xC0u) == 0x80u;
    }

    [[nodiscard]] std::int32_t Columns(StringView text) {
        std::int32_t columns = 0;
        for (std::size_t index = 0; index < text.Size(); ++index) {
            if (!IsContinuation(text[index])) ++columns;
        }
        return columns;
    }

    [[nodiscard]] bool IsKey(const Event& event, Key key) {
        return event.key == static_cast<std::uint32_t>(key);
    }

} /* namespace */

CodeEdit::CodeEdit() {
    m_focusable = true;
    m_buffer.SetMultiline(true);
    m_buffer.SetMaxLength(MAX_LENGTH);
    m_buffer.SetUndoEnabled(true);
}

bool CodeEdit::SetText(StringView text) {
    m_buffer.SetText(text);
    m_buffer.SetCursor(0);
    m_top_line = 0;
    m_scroll_x = 0;
    m_modified = false;
    return text.Size() <= MAX_LENGTH;
}

void CodeEdit::SetLanguage(StringView language) { SetLanguage(LanguageFromId(language)); }

void CodeEdit::SetLanguage(CodeLanguage language) {
    m_language = language;
    m_styled_revision = 0xFFFFFFFFu;
}

void CodeEdit::SetScale(std::int32_t scale) {
    m_scale = scale < 1 ? 1 : (scale > 3 ? 3 : scale);
    m_follow_cursor = true;
}

void CodeEdit::GotoLine(std::size_t line) {
    m_top_line = line;
    m_buffer.SetCursor(m_buffer.LineStartAt(line));
    m_follow_cursor = true;
}

void CodeEdit::RefreshLines() const {
    if (m_lines_revision == m_buffer.Revision()) return;
    m_line_count = m_buffer.LineCount();
    m_lines_revision = m_buffer.Revision();
}

std::size_t CodeEdit::LineCount() const {
    RefreshLines();
    return m_line_count;
}

std::size_t CodeEdit::CursorLine() const { return m_buffer.LineIndex(m_buffer.Cursor()) + 1; }

std::size_t CodeEdit::CursorColumn() const { return m_buffer.Column(m_buffer.Cursor()) + 1; }

bool CodeEdit::Edited(bool changed) {
    if (changed) m_modified = true;
    m_follow_cursor = true;
    return changed;
}

bool CodeEdit::Undo() { return Edited(m_buffer.Undo()); }
bool CodeEdit::Redo() { return Edited(m_buffer.Redo()); }
bool CodeEdit::Cut() { return Edited(m_buffer.Cut()); }
bool CodeEdit::Paste() { return Edited(m_buffer.Paste()); }
bool CodeEdit::InsertText(StringView text) { return Edited(m_buffer.Insert(text)); }

bool CodeEdit::Indent() {
    static const char SPACES[] = "    ";
    return Edited(m_buffer.IndentLines(StringView{SPACES, shell::INDENT_WIDTH}));
}

bool CodeEdit::Dedent() { return Edited(m_buffer.DedentLines(shell::INDENT_WIDTH)); }

bool CodeEdit::Comment() {
    const StringView prefix = CommentPrefix(m_language);
    return Edited(!prefix.Empty() && m_buffer.CommentLines(prefix));
}

bool CodeEdit::Uncomment() {
    const StringView prefix = CommentPrefix(m_language);
    return Edited(!prefix.Empty() && m_buffer.UncommentLines(prefix));
}

bool CodeEdit::ToggleComment() {
    const StringView prefix = CommentPrefix(m_language);
    return Edited(!prefix.Empty() && m_buffer.ToggleComment(prefix));
}

std::size_t CodeEdit::OffsetAt(gfx::Point<std::int32_t> point) const {
    std::int32_t row = m_cell_height > 0 ? (point.y - m_text_y) / m_cell_height : 0;
    if (point.y < m_text_y) row = -1;
    std::size_t line = m_top_line;
    if (row < 0) {
        line = m_top_line > 0 ? m_top_line - 1 : 0;
    } else {
        line += static_cast<std::size_t>(row);
    }
    const std::size_t count = LineCount();
    if (line >= count) return m_buffer.Size();
    std::int32_t column = m_cell_width > 0 ? (point.x - m_text_x + m_scroll_x + m_cell_width / 2) / m_cell_width : 0;
    if (column < 0) column = 0;
    return m_buffer.PositionInLine(m_buffer.LineStartAt(line), static_cast<std::size_t>(column));
}

void CodeEdit::EnsureCursorVisible() {
    const std::size_t line = m_buffer.LineIndex(m_buffer.Cursor());
    if (line < m_top_line) m_top_line = line;
    if (m_visible_lines > 0 && line >= m_top_line + m_visible_lines) m_top_line = line + 1 - m_visible_lines;
    const auto column = static_cast<std::int32_t>(m_buffer.Column(m_buffer.Cursor()));
    const std::int32_t x = column * m_cell_width;
    const std::int32_t width = m_visible_columns * m_cell_width;
    if (x < m_scroll_x) m_scroll_x = x;
    if (x > m_scroll_x + width - m_cell_width) m_scroll_x = x - width + m_cell_width;
    if (m_scroll_x < 0) m_scroll_x = 0;
}

void CodeEdit::InsertNewline() {
    // Indentation de la ligne courante conservee ; un niveau de plus apres
    // une ouvrante en Aura Shell.
    const StringView text = m_buffer.Text();
    const std::size_t cursor = m_buffer.SelectionStart();
    const std::size_t indent = CodeIndentAfter(m_language, text.Sub(0, cursor));
    String insertion;
    insertion.PushBack('\n');
    for (std::size_t index = 0; index < indent; ++index) insertion.PushBack(' ');
    (void)m_buffer.Insert(insertion.View());
}

bool CodeEdit::OnEvent(const Event& event) {
    if (!m_visible || !m_enabled) return false;

    if (event.type == EventType::Wheel) {
        if (!m_bounds.Contains(event.position)) return false;
        const std::int32_t amount = event.wheel * 3;
        if (event.shift) {
            m_scroll_x -= amount * m_cell_width;
            if (m_scroll_x < 0) m_scroll_x = 0;
        } else if (amount > 0) {
            const auto lines = static_cast<std::size_t>(amount);
            m_top_line = m_top_line > lines ? m_top_line - lines : 0;
        } else {
            m_top_line += static_cast<std::size_t>(-amount);
            const std::size_t count = LineCount();
            if (m_top_line >= count) m_top_line = count > 0 ? count - 1 : 0;
        }
        m_follow_cursor = false;
        return true;
    }
    if (event.type == EventType::MouseDown) {
        if ((event.buttons & LEFT) == 0 || !m_bounds.Contains(event.position)) return false;
        SetFocus(true);
        const std::size_t offset = OffsetAt(event.position);
        const auto now = static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
        if (now - m_last_click_ms < DOUBLE_CLICK_MS) {
            m_buffer.SelectWordAt(offset);
            m_last_click_ms = 0;
            return true;
        }
        m_last_click_ms = now;
        m_buffer.SetCursor(offset, event.shift);
        m_dragging = true;
        return true;
    }
    if (event.type == EventType::MouseMove) {
        if (!m_dragging) return false;
        m_buffer.SetCursor(OffsetAt(event.position), true);
        m_follow_cursor = true;
        return true;
    }
    if (event.type == EventType::MouseUp) {
        const bool was = m_dragging;
        m_dragging = false;
        return was;
    }
    if (!m_focused) return false;

    const bool editable = !m_buffer.ReadOnly();
    if (event.type == EventType::KeyDown) {
        if (IsKey(event, Key::Enter) || IsKey(event, Key::KP_Enter)) {
            if (!editable) return false;
            InsertNewline();
            m_modified = true;
            m_follow_cursor = true;
            return true;
        }
        if (IsKey(event, Key::Tab)) {
            if (!editable) return false;
            bool multiline = false;
            if (m_buffer.HasSelection()) {
                std::size_t first = 0;
                std::size_t last = 0;
                m_buffer.SelectedLines(first, last);
                for (std::size_t index = first; index < last && !multiline; ++index) {
                    multiline = m_buffer.Text()[index] == '\n';
                }
            }
            if (event.shift) {
                (void)Dedent();
            } else if (multiline) {
                (void)Indent();
            } else {
                const std::size_t column = m_buffer.Column(m_buffer.SelectionStart());
                static const char SPACES[] = "    ";
                (void)InsertText(StringView{SPACES, 4 - column % 4});
            }
            m_follow_cursor = true;
            return true;
        }
        if (event.control && !event.alt && editable) {
            if (event.key == '/' || event.key == ':') {  // Ctrl+/ (AZERTY : Ctrl+:)
                (void)ToggleComment();
                return true;
            }
            if (event.key == ']') {
                (void)Indent();
                return true;
            }
            if (event.key == '[') {
                (void)Dedent();
                return true;
            }
        }
        if (IsKey(event, Key::PageUp) || IsKey(event, Key::PageDown)) {
            const std::size_t page = m_visible_lines > 1 ? m_visible_lines - 1 : 1;
            for (std::size_t step = 0; step < page; ++step) {
                const bool moved = IsKey(event, Key::PageUp) ? m_buffer.MoveUp(event.shift)
                                                             : m_buffer.MoveDown(event.shift);
                if (!moved) break;
            }
            m_follow_cursor = true;
            return true;
        }
        if (IsKey(event, Key::Escape) && m_buffer.HasSelection()) {
            m_buffer.ClearSelection();
            return true;
        }
    }
    const EditBuffer::Outcome outcome = m_buffer.HandleEvent(event);
    if (outcome == EditBuffer::Outcome::Ignored) return false;
    if (outcome == EditBuffer::Outcome::Changed) m_modified = true;
    m_follow_cursor = true;
    return true;
}

void CodeEdit::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) return;
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    if (m_focused) canvas.DrawRoundedRect(m_bounds, 4, theme.palette.accent.WithAlpha(160), 1);

    const gfx::FontRole previous = canvas.GetFontRole();
    canvas.SetFontRole(gfx::FontRole::Monospace);
    m_cell_width = gfx::Canvas::CharWidth(m_scale, gfx::FontRole::Monospace);
    m_cell_height = gfx::Canvas::LineHeight(m_scale, gfx::FontRole::Monospace);
    if (m_cell_width < 1) m_cell_width = 8;
    if (m_cell_height < 1) m_cell_height = 16;

    const StringView text = m_buffer.Text();
    const std::size_t line_count = LineCount();

    // Gouttiere des numeros : autant de chiffres que la derniere ligne.
    std::int32_t digits = 1;
    for (std::size_t value = line_count; value >= 10; value /= 10) ++digits;
    const std::int32_t gutter = m_line_numbers ? (digits + 2) * m_cell_width : 0;
    const gfx::Rect<std::int32_t> inner = m_bounds.Inset(PADDING);
    m_text_x = inner.x + gutter;
    m_text_y = inner.y;
    m_visible_lines = static_cast<std::size_t>(inner.height / m_cell_height > 0 ? inner.height / m_cell_height : 1);
    m_visible_columns = (inner.width - gutter) / m_cell_width > 0 ? (inner.width - gutter) / m_cell_width : 1;
    if (m_follow_cursor) {
        EnsureCursorVisible();
        m_follow_cursor = false;
    }

    const bool highlight = m_language != CodeLanguage::Text;
    if (highlight && (m_styled_revision != m_buffer.Revision() || m_styles.GetLength() != text.Size())) {
        m_styles.Clear();
        m_styles.Reserve(text.Size() + 1);
        auto* syntax = static_cast<shell::SyntaxStyle*>(malloc(text.Size() + 1));
        if (syntax != nullptr) {
            HighlightCode(m_language, text, syntax);
            for (std::size_t index = 0; index < text.Size(); ++index) {
                m_styles.PushBack(static_cast<char>(StyleByte(syntax[index])));
            }
            free(syntax);
        }
        m_styled_revision = m_buffer.Revision();
    }
    const bool styled = highlight && m_styles.GetLength() == text.Size();

    const gfx::Rect<std::int32_t> text_clip{m_text_x, inner.y, inner.Right() - m_text_x, inner.height};
    const std::size_t selection_start = m_buffer.SelectionStart();
    const std::size_t selection_end = m_buffer.SelectionEnd();
    const std::size_t cursor_line = m_buffer.LineIndex(m_buffer.Cursor());

    // Debut de la premiere ligne visible, une seule fois ; les suivantes
    // commencent apres la fin de la precedente.
    std::size_t next_start = m_buffer.LineStartAt(m_top_line);
    for (std::size_t row = 0; row < m_visible_lines; ++row) {
        const std::size_t line = m_top_line + row;
        if (line >= line_count) break;
        const std::size_t start = next_start;
        const std::size_t end = m_buffer.LineEnd(start);
        next_start = end + 1;
        const std::int32_t y = inner.y + static_cast<std::int32_t>(row) * m_cell_height;
        const std::int32_t x = m_text_x - m_scroll_x;

        if (line == cursor_line && m_focused) {
            canvas.FillRect(gfx::Rect<std::int32_t>{inner.x, y, inner.width, m_cell_height},
                            theme.palette.surface_hover.WithAlpha(120));
        }
        if (m_line_numbers) {
            aura::kernel::lib::BasicText<24> number;
            number.AppendUnsigned(line + 1);
            const std::int32_t number_x = inner.x + (digits - static_cast<std::int32_t>(number.Size())) * m_cell_width;
            canvas.DrawTextClipped(gfx::Rect<std::int32_t>{inner.x, y, gutter, m_cell_height}, number_x, y,
                                   number.View(), line == cursor_line ? theme.palette.text : theme.palette.text_dim,
                                   m_scale);
        }
        // Selection : du debut de la ligne (ou de la selection) a sa fin,
        // retour a la ligne compris quand la selection le traverse.
        if (selection_end > start && selection_start <= end && selection_end != selection_start) {
            const std::size_t from = selection_start > start ? selection_start : start;
            const std::size_t to = selection_end < end ? selection_end : end;
            const std::int32_t left = Columns(text.Sub(start, from - start));
            std::int32_t width = Columns(text.Sub(from, to - from));
            if (selection_end > end) ++width;
            gfx::Rect<std::int32_t> area{x + left * m_cell_width, y, width * m_cell_width, m_cell_height};
            if (area.x < text_clip.x) {
                area.width -= text_clip.x - area.x;
                area.x = text_clip.x;
            }
            if (area.width > 0) canvas.FillRect(area, theme.palette.selection);
        }
        // Texte, par segments de meme style.
        const gfx::Rect<std::int32_t> clip{text_clip.x, y, text_clip.width, m_cell_height};
        std::size_t segment = start;
        std::int32_t column = 0;
        while (segment < end) {
            std::size_t segment_end = segment + 1;
            if (styled) {
                while (segment_end < end && m_styles[segment_end] == m_styles[segment]) ++segment_end;
            } else {
                segment_end = end;
            }
            const StringView run = text.Sub(segment, segment_end - segment);
            const gfx::Color color =
                styled ? StyleColor(theme, static_cast<std::uint8_t>(m_styles[segment])) : theme.palette.text;
            canvas.DrawTextClipped(clip, x + column * m_cell_width, y, run, color, m_scale);
            column += Columns(run);
            segment = segment_end;
        }
        if (line == cursor_line && m_focused) {
            const std::int32_t cursor_x =
                x + Columns(text.Sub(start, m_buffer.Cursor() - start)) * m_cell_width;
            if (cursor_x >= text_clip.x - 1 && cursor_x <= text_clip.Right()) {
                canvas.FillRect(gfx::Rect<std::int32_t>{cursor_x, y, 2, m_cell_height}, theme.palette.accent);
            }
        }
    }
    canvas.SetFontRole(previous);
}

gfx::Size<std::int32_t> CodeEdit::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

} /* namespace aura::ui */
