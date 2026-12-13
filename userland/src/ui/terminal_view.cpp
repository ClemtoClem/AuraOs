#include "ui/terminal_view.hpp"

#include "kernel/memory.hpp"
#include "runtime/clipboard.hpp"
#include "shell/highlight.hpp"
#include "sys/abi.hpp"

namespace aura::ui {

namespace {

    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;

    constexpr std::int32_t TEXT_INSET = 8;
    constexpr std::int32_t MIN_THUMB = 16;

    [[nodiscard]] bool IsContinuation(char character) {
        return (static_cast<unsigned char>(character) & 0xC0u) == 0x80u;
    }

    [[nodiscard]] std::size_t Columns(StringView text) {
        std::size_t columns = 0;
        for (std::size_t index = 0; index < text.Size(); ++index) {
            if (!IsContinuation(text[index])) ++columns;
        }
        return columns;
    }

    /// Octet ou commence la colonne `column` (fin du texte au-dela).
    [[nodiscard]] std::size_t ByteAtColumn(StringView text, std::size_t column) {
        for (std::size_t index = 0; index < text.Size(); ++index) {
            if (IsContinuation(text[index])) continue;
            if (column == 0) return index;
            --column;
        }
        return text.Size();
    }

    [[nodiscard]] std::uint32_t RowsFor(std::size_t columns, std::int32_t width) {
        if (width < 1) width = 1;
        const auto per_row = static_cast<std::uint32_t>(width);
        const auto size = static_cast<std::uint32_t>(columns);
        return size == 0 ? 1u : (size + per_row - 1u) / per_row;
    }

    [[nodiscard]] bool IsWord(char character) {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
               (character >= '0' && character <= '9') || character == '_' || character == '-' ||
               character == '.' || character == '/' || (static_cast<unsigned char>(character) & 0x80u) != 0;
    }

    [[nodiscard]] bool IsKey(const Event& event, Key key) {
        return event.key == static_cast<std::uint32_t>(key);
    }

    [[nodiscard]] std::uint64_t NowMs() {
        return static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
    }

    void AppendSpaces(String& text, std::size_t count) {
        for (std::size_t index = 0; index < count; ++index) text.PushBack(' ');
    }

    /// Coloration d'un texte dans un tampon d'octets de style.
    void HighlightInto(StringView source, String& styles) {
        styles.Clear();
        styles.Reserve(source.Size());
        auto* syntax = static_cast<shell::SyntaxStyle*>(malloc(source.Size() + 1));
        for (std::size_t index = 0; index < source.Size(); ++index) {
            styles.PushBack(static_cast<char>(StyleByte(TextStyle::Normal)));
        }
        if (syntax == nullptr) return;
        shell::Highlight(source, syntax);
        for (std::size_t index = 0; index < source.Size(); ++index) {
            styles[index] = static_cast<char>(StyleByte(syntax[index]));
        }
        free(syntax);
    }

} /* namespace */

TerminalView::TerminalView() {
    m_focusable = true;
    m_input.SetMultiline(true);
    m_input.SetMaxLength(MAX_INPUT);
    m_secret_input.SetMaxLength(127);
    m_secret_input.SetSecret(true);
    SetPrompt("aura> ");
    Clear();
}

void TerminalView::SetPrompt(StringView prompt) {
    m_prompt.Assign(prompt);
    // Invite de continuation de meme largeur : `aura> ` donne `....> `.
    const std::size_t columns = Columns(prompt);
    m_continuation.Clear();
    for (std::size_t index = 0; index + 2 < columns; ++index) m_continuation.Append('.');
    m_continuation.Append("> ");
}

StringView TerminalView::PromptFor(std::size_t line) const {
    return line == 0 ? m_prompt.View() : m_continuation.View();
}

// ============================================================================
// JOURNAL
// ============================================================================

TerminalView::LineData& TerminalView::LineAt(std::size_t index) {
    return m_lines[(m_head + index) % (m_lines.GetSize() == 0 ? 1 : m_lines.GetSize())];
}

const TerminalView::LineData& TerminalView::LineAt(std::size_t index) const {
    return m_lines[(m_head + index) % (m_lines.GetSize() == 0 ? 1 : m_lines.GetSize())];
}

void TerminalView::NewLine() {
    if (m_lines.GetSize() < MAX_LINES) {
        m_lines.EmplaceBack();
        return;
    }
    // Anneau plein : la plus ancienne ligne devient la nouvelle derniere,
    // ses tampons sont reutilises.
    LineData& recycled = m_lines[m_head];
    recycled.text.Clear();
    recycled.styles.Clear();
    recycled.columns = 0;
    m_head = (m_head + 1) % MAX_LINES;
    ++m_first_id;
}

void TerminalView::AppendToCurrent(StringView text, const std::uint8_t* styles, std::uint8_t style) {
    if (m_lines.GetSize() == 0) NewLine();
    for (std::size_t index = 0; index < text.Size(); ++index) {
        const char character = text[index];
        const auto byte_style = static_cast<char>(styles != nullptr ? styles[index] : style);
        if (character == '\r') continue;
        if (character == '\n') {
            NewLine();
            continue;
        }
        LineData* line = &LineAt(m_lines.GetSize() - 1);
        if (character == '\t') {
            const std::size_t spaces = 4 - (line->columns % 4);
            for (std::size_t space = 0; space < spaces; ++space) {
                line->text.PushBack(' ');
                line->styles.PushBack(byte_style);
                ++line->columns;
            }
            continue;
        }
        if (static_cast<unsigned char>(character) < 0x20) continue;
        if (line->text.GetLength() >= MAX_LINE_BYTES && !IsContinuation(character)) {
            NewLine();
            line = &LineAt(m_lines.GetSize() - 1);
        }
        line->text.PushBack(character);
        line->styles.PushBack(byte_style);
        if (!IsContinuation(character)) ++line->columns;
    }
}

void TerminalView::Write(StringView text, TextStyle style) {
    AppendToCurrent(text, nullptr, StyleByte(style));
    ClampScroll();
}

void TerminalView::WriteLine(StringView text, TextStyle style) {
    Write(text, style);
    Write(StringView{"\n", 1}, style);
}

void TerminalView::WriteCode(StringView source) {
    String styles;
    HighlightInto(source, styles);
    AppendToCurrent(source, reinterpret_cast<const std::uint8_t*>(styles.ToCStr()), 0);
    ClampScroll();
}

void TerminalView::Clear() {
    m_lines.Clear();
    m_head = 0;
    m_first_id += MAX_LINES;  // les anciennes marques de selection deviennent invalides
    m_scroll = 0;
    m_scroll_x = 0;
    m_selection_active = false;
    NewLine();
}

void TerminalView::SetWrap(bool wrap) {
    if (m_wrap == wrap) return;
    m_wrap = wrap;
    m_scroll = 0;
    m_scroll_x = 0;
    ClampScroll();
}

StringView TerminalView::Line(std::size_t index) const {
    if (index >= m_lines.GetSize()) return StringView{};
    return LineAt(index).text.View();
}

std::uint8_t TerminalView::StyleAt(std::size_t index, std::size_t offset) const {
    if (index >= m_lines.GetSize()) return 0;
    const LineData& line = LineAt(index);
    if (offset >= line.styles.GetLength()) return 0;
    return static_cast<std::uint8_t>(line.styles.View()[offset]);
}

bool TerminalView::LineIndexOf(std::uint64_t id, std::size_t& index) const {
    if (id < m_first_id || id >= m_first_id + m_lines.GetSize()) return false;
    index = static_cast<std::size_t>(id - m_first_id);
    return true;
}

void TerminalView::CopyText(String& destination) const {
    destination.Clear();
    for (std::size_t index = 0; index < m_lines.GetSize(); ++index) {
        destination.Append(Line(index));
        destination.PushBack('\n');
    }
}

// ============================================================================
// SELECTION
// ============================================================================

void TerminalView::SelectRange(std::size_t first_line, std::size_t first_offset, std::size_t last_line,
                               std::size_t last_offset) {
    m_selection_anchor = Mark{m_first_id + first_line, first_offset};
    m_selection_caret = Mark{m_first_id + last_line, last_offset};
    m_selection_active = true;
}

bool TerminalView::OrderedSelection(Mark& first, Mark& last) const {
    if (!m_selection_active) return false;
    first = m_selection_anchor;
    last = m_selection_caret;
    if (last.line < first.line || (last.line == first.line && last.offset < first.offset)) {
        const Mark swap = first;
        first = last;
        last = swap;
    }
    if (first.line == last.line && first.offset == last.offset) return false;
    // Lignes sorties du journal : la selection commence a la plus ancienne.
    if (first.line < m_first_id) first = Mark{m_first_id, 0};
    return last.line >= m_first_id;
}

bool TerminalView::HasSelection() const {
    Mark first;
    Mark last;
    return OrderedSelection(first, last) || m_input.HasSelection();
}

bool TerminalView::CopySelection(String& destination) const {
    destination.Clear();
    Mark first;
    Mark last;
    if (OrderedSelection(first, last)) {
        for (std::uint64_t id = first.line; id <= last.line; ++id) {
            std::size_t index = 0;
            if (!LineIndexOf(id, index)) continue;
            const StringView text = Line(index);
            std::size_t start = id == first.line ? first.offset : 0;
            std::size_t end = id == last.line ? last.offset : text.Size();
            if (start > text.Size()) start = text.Size();
            if (end > text.Size()) end = text.Size();
            if (end > start) destination.Append(text.Sub(start, end - start));
            // Le retour a la ligne est copie si la selection le depasse.
            if (id != last.line || last.offset > text.Size()) destination.PushBack('\n');
        }
        return true;
    }
    if (!m_secret && m_input.HasSelection()) {
        destination = m_input.Selection();
        return true;
    }
    return false;
}

void TerminalView::SelectWordInLog(std::uint64_t line, std::size_t offset) {
    std::size_t index = 0;
    if (!LineIndexOf(line, index)) return;
    const StringView text = Line(index);
    if (offset > text.Size()) offset = text.Size();
    std::size_t start = offset;
    std::size_t end = offset;
    while (start > 0 && IsWord(text[start - 1])) --start;
    while (end < text.Size() && IsWord(text[end])) ++end;
    m_selection_anchor = Mark{line, start};
    m_selection_caret = Mark{line, end};
    m_selection_active = end > start;
}

// ============================================================================
// SAISIE
// ============================================================================

void TerminalView::AppendInput(StringView text) {
    EditBuffer& buffer = m_secret ? m_secret_input : m_input;
    (void)buffer.Insert(text);
    m_scroll = 0;
}

void TerminalView::BeginSecret(StringView prompt) {
    if (!m_secret) m_saved_prompt = m_prompt;
    m_secret = true;
    m_prompt.Assign(prompt);
    m_secret_input.Wipe();
    m_help_open = false;
    m_scroll = 0;
}

void TerminalView::FinishSecret(bool cancelled) {
    // Le journal ne garde que l'invite : ni le texte, ni sa longueur.
    Write(m_prompt.View(), TextStyle::Prompt);
    Write(cancelled ? StringView{"(annule)\n"} : StringView{"\n"}, TextStyle::Dim);
    m_secret = false;
    SetPrompt(m_saved_prompt.View());
    aura::kernel::lib::BasicText<128> secret;
    secret.Assign(m_secret_input.Text());
    m_secret_input.Wipe();
    if (m_secret_callback != nullptr) {
        m_secret_callback(m_secret_context, cancelled ? StringView{} : secret.View(), cancelled);
    }
    volatile char* data = secret.Data();
    for (std::size_t index = 0; index < secret.CAPACITY; ++index) data[index] = 0;
}

void TerminalView::AbortSecret() {
    if (!m_secret) return;
    m_secret = false;
    SetPrompt(m_saved_prompt.View());
    m_secret_input.Wipe();
}

void TerminalView::Submit() {
    if (m_secret) {
        FinishSecret(false);
        return;
    }
    const String command{m_input.Text()};

    // Echo colore : invite, puis invite de continuation pour chaque ligne.
    String styles;
    HighlightInto(command.View(), styles);
    const StringView text = command.View();
    std::size_t line_start = 0;
    std::size_t line = 0;
    while (true) {
        std::size_t line_end = line_start;
        while (line_end < text.Size() && text[line_end] != '\n') ++line_end;
        Write(PromptFor(line), line == 0 ? TextStyle::Prompt : TextStyle::Dim);
        AppendToCurrent(text.Sub(line_start, line_end - line_start),
                        reinterpret_cast<const std::uint8_t*>(styles.ToCStr()) + line_start, 0);
        AppendToCurrent(StringView{"\n", 1}, nullptr, 0);
        if (line_end >= text.Size()) break;
        line_start = line_end + 1;
        ++line;
    }

    runtime::CommandHistory* history = m_history != nullptr ? m_history : &runtime::CommandHistory::Shared();
    history->Add(text);
    m_recalling = false;
    m_draft.Clear();
    m_input.Clear();
    m_scroll = 0;
    m_scroll_x = 0;
    m_input_scroll = 0;
    m_selection_active = false;
    ClampScroll();

    if (m_callback != nullptr) m_callback(m_context, text);
}

void TerminalView::CancelInput() {
    // Comme Ctrl+C dans un shell : la ligne reste visible, marquee ^C.
    const StringView text = m_input.Text();
    std::size_t first_end = 0;
    while (first_end < text.Size() && text[first_end] != '\n') ++first_end;
    Write(m_prompt.View(), TextStyle::Prompt);
    WriteCode(text.Sub(0, first_end));
    if (first_end < text.Size()) Write(" ...", TextStyle::Dim);
    WriteLine("^C", TextStyle::Dim);
    m_input.Clear();
    m_recalling = false;
    m_draft.Clear();
    m_input_scroll = 0;
}

void TerminalView::InsertNewline() {
    const StringView text = m_input.Text();
    const std::size_t cursor = m_input.SelectionStart();
    const std::size_t indent = shell::IndentAfter(text.Sub(0, cursor));

    // Curseur juste devant une fermante (`{|}`) : elle passe sur sa propre
    // ligne, un niveau plus a gauche, et le curseur reste sur la ligne vide.
    std::size_t next = m_input.SelectionEnd();
    while (next < text.Size() && text[next] == ' ') ++next;
    const bool closing = next < text.Size() && (text[next] == '}' || text[next] == ']' || text[next] == ')');

    String insertion;
    insertion.PushBack('\n');
    AppendSpaces(insertion, indent);
    std::size_t cursor_after = 0;
    if (closing && indent >= shell::INDENT_WIDTH) {
        cursor_after = insertion.GetLength();
        insertion.PushBack('\n');
        AppendSpaces(insertion, indent - shell::INDENT_WIDTH);
        // Les blancs entre le curseur et la fermante disparaissent.
        m_input.Select(cursor, next);
    }
    const std::size_t start = m_input.SelectionStart();
    (void)m_input.Insert(insertion.View());
    if (closing && indent >= shell::INDENT_WIDTH) m_input.SetCursor(start + cursor_after);
}

void TerminalView::TypeClosing(char closing) {
    if (!m_input.HasSelection()) {
        const StringView text = m_input.Text();
        const std::size_t cursor = m_input.Cursor();
        const std::size_t line_start = m_input.LineStart(cursor);
        bool blank = line_start != 0;
        for (std::size_t index = line_start; index < cursor; ++index) {
            if (text[index] != ' ') {
                blank = false;
                break;
            }
        }
        if (blank) {
            const std::size_t depth = shell::Analyze(text.Sub(0, line_start)).depth;
            const std::size_t target = depth > 0 ? (depth - 1) * shell::INDENT_WIDTH : 0;
            if (cursor - line_start != target) {
                String spaces;
                AppendSpaces(spaces, target);
                m_input.Select(line_start, cursor);
                (void)m_input.Insert(spaces.View());
            }
        }
    }
    (void)m_input.InsertCodepoint(static_cast<std::uint8_t>(closing));
}

void TerminalView::HandleTab(bool shift) {
    if (shift) {
        // Desindente la ligne du curseur.
        const StringView text = m_input.Text();
        const std::size_t cursor = m_input.Cursor();
        const std::size_t line_start = m_input.LineStart(cursor);
        std::size_t spaces = 0;
        while (line_start + spaces < text.Size() && text[line_start + spaces] == ' ' &&
               spaces < shell::INDENT_WIDTH) {
            ++spaces;
        }
        if (spaces == 0) return;
        m_input.Select(line_start, line_start + spaces);
        (void)m_input.DeleteSelection();
        m_input.SetCursor(cursor >= line_start + spaces ? cursor - spaces : line_start);
        return;
    }

    aura::kernel::lib::BasicText<256> cwd;
    shell::CompletionSources sources = m_sources;
    if (sources.working_directory.Empty()) {
        runtime::ShellSymbols::Shared().WorkingDirectory(cwd);
        sources.working_directory = cwd.View();
    }
    shell::Completion completion;
    shell::Complete(m_input.Text(), m_input.Cursor(), sources, completion);

    if (completion.indent) {
        const std::size_t column = m_input.Column(m_input.Cursor());
        String spaces;
        AppendSpaces(spaces, shell::INDENT_WIDTH - column % shell::INDENT_WIDTH);
        (void)m_input.Insert(spaces.View());
        return;
    }
    const std::size_t count = completion.candidates.GetSize();
    if (count == 0) return;
    const std::size_t typed = completion.end - completion.start;
    StringView replacement;
    if (count == 1) {
        replacement = completion.candidates[0].replacement.View();
    } else if (completion.common.GetLength() > typed) {
        replacement = completion.common.View();
    }
    if (!replacement.Empty()) {
        m_input.Select(completion.start, completion.end);
        (void)m_input.Insert(replacement);
        return;
    }

    // Plusieurs choix sans prefixe commun plus long : la liste, une fois par
    // etat de la saisie (un second Tab ne la repete pas).
    if (m_listed_revision == m_input.Revision()) return;
    m_listed_revision = m_input.Revision();
    std::size_t width = 0;
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t columns = Columns(completion.candidates[index].label.View());
        if (columns > width) width = columns;
    }
    width += 2;
    std::size_t per_line = static_cast<std::size_t>(m_visible_columns > 0 ? m_visible_columns : 80) / width;
    if (per_line == 0) per_line = 1;
    String line;
    for (std::size_t index = 0; index < count; ++index) {
        const StringView label = completion.candidates[index].label.View();
        line.Append(label);
        if ((index + 1) % per_line == 0 || index + 1 == count) {
            WriteLine(line.View(), TextStyle::Dim);
            line.Clear();
        } else {
            AppendSpaces(line, width - Columns(label));
        }
    }
    m_scroll = 0;
}

void TerminalView::RecallHistory(bool older) {
    runtime::CommandHistory* history = m_history != nullptr ? m_history : &runtime::CommandHistory::Shared();
    const std::size_t count = history->Count();
    const std::uint32_t generation = history->Generation();
    if (!m_recalling || generation != m_history_generation) {
        m_history_cursor = count;
        m_history_generation = generation;
        if (!m_recalling) m_draft = m_input.Text();
        m_recalling = true;
    }
    String entry;
    if (older) {
        if (m_history_cursor == 0 || !history->At(m_history_cursor - 1, entry)) return;
        --m_history_cursor;
        m_input.SetText(entry.View());
        return;
    }
    if (m_history_cursor + 1 < count && history->At(m_history_cursor + 1, entry)) {
        ++m_history_cursor;
        m_input.SetText(entry.View());
        return;
    }
    if (m_history_cursor < count) {
        // Au-dela de la plus recente : le brouillon revient.
        m_history_cursor = count;
        m_input.SetText(m_draft.View());
    }
}

void TerminalView::EnsureStyles() {
    if (m_styled_revision == m_input.Revision() && m_input_styles.GetLength() == m_input.Size()) return;
    HighlightInto(m_input.Text(), m_input_styles);
    m_styled_revision = m_input.Revision();
}

// ============================================================================
// DEFILEMENT
// ============================================================================

std::uint32_t TerminalView::TotalRows(std::int32_t columns) const {
    if (!m_wrap) return static_cast<std::uint32_t>(m_lines.GetSize() == 0 ? 1 : m_lines.GetSize());
    std::uint32_t rows = 0;
    for (std::size_t index = 0; index < m_lines.GetSize(); ++index) {
        rows += RowsFor(LineAt(index).columns, columns);
    }
    return rows == 0 ? 1u : rows;
}

void TerminalView::ClampScroll() {
    const std::uint32_t total = TotalRows(m_visible_columns);
    const std::uint32_t maximum = total > m_visible_rows ? total - m_visible_rows : 0;
    if (m_scroll > maximum) m_scroll = maximum;
    const std::int32_t maximum_x =
        m_max_columns > m_visible_columns ? (m_max_columns - m_visible_columns) * m_cell_width : 0;
    if (m_scroll_x > maximum_x) m_scroll_x = maximum_x;
    if (m_scroll_x < 0) m_scroll_x = 0;
}

void TerminalView::ScrollBy(std::int32_t lines) {
    if (lines > 0) {
        m_scroll += static_cast<std::uint32_t>(lines);
    } else if (lines < 0) {
        const auto amount = static_cast<std::uint32_t>(-lines);
        m_scroll = m_scroll > amount ? m_scroll - amount : 0;
    }
    ClampScroll();
}

void TerminalView::ScrollColumnsBy(std::int32_t columns) {
    if (m_wrap) return;
    m_scroll_x += columns * m_cell_width;
    ClampScroll();
}

void TerminalView::ScrollToBottom() {
    m_scroll = 0;
    m_scroll_x = 0;
}

void TerminalView::UpdateScrollFromVertical(gfx::Point<std::int32_t> point) {
    const std::int32_t travel = m_vertical_track.height - MIN_THUMB;
    if (travel <= 0 || m_total_rows <= m_visible_rows) {
        m_scroll = 0;
        return;
    }
    std::int32_t offset = point.y - m_vertical_track.y - MIN_THUMB / 2;
    if (offset < 0) offset = 0;
    if (offset > travel) offset = travel;
    const std::uint32_t maximum = m_total_rows - m_visible_rows;
    const auto position = static_cast<std::uint32_t>((static_cast<std::uint64_t>(offset) * maximum) /
                                                     static_cast<std::uint64_t>(travel));
    m_scroll = maximum - position;
}

void TerminalView::UpdateScrollFromHorizontal(gfx::Point<std::int32_t> point) {
    if (m_wrap || m_max_columns <= m_visible_columns) {
        m_scroll_x = 0;
        return;
    }
    const std::int32_t travel = m_horizontal_track.width - MIN_THUMB;
    if (travel <= 0) {
        m_scroll_x = 0;
        return;
    }
    std::int32_t offset = point.x - m_horizontal_track.x - MIN_THUMB / 2;
    if (offset < 0) offset = 0;
    if (offset > travel) offset = travel;
    const std::int32_t maximum = (m_max_columns - m_visible_columns) * m_cell_width;
    m_scroll_x = static_cast<std::int32_t>((static_cast<std::int64_t>(offset) * maximum) /
                                           static_cast<std::int64_t>(travel));
}

// ============================================================================
// SOURIS
// ============================================================================

std::size_t TerminalView::OffsetInRow(const VisibleRow& row, std::int32_t x) const {
    StringView text;
    if (row.input) {
        text = m_input.Text();
    } else {
        std::size_t index = 0;
        if (!LineIndexOf(row.line, index)) return 0;
        text = Line(index);
    }
    if (row.start > text.Size()) return text.Size();
    const std::size_t end = row.end < text.Size() ? row.end : text.Size();
    const StringView segment = text.Sub(row.start, end - row.start);
    std::int32_t column = m_cell_width > 0 ? (x - row.x + m_cell_width / 2) / m_cell_width : 0;
    if (column < 0) column = 0;
    return row.start + ByteAtColumn(segment, static_cast<std::size_t>(column));
}

bool TerminalView::HitTest(gfx::Point<std::int32_t> point, VisibleRow& row, std::size_t& offset) const {
    if (m_row_count == 0) return false;
    const VisibleRow* best = nullptr;
    for (std::size_t index = 0; index < m_row_count; ++index) {
        const VisibleRow& candidate = m_rows[index];
        if (point.y >= candidate.y && point.y < candidate.y + m_cell_height) {
            best = &candidate;
            break;
        }
    }
    if (best == nullptr) {
        // Au-dessus ou au-dessous du texte : la rangee la plus proche.
        best = &m_rows[0];
        for (std::size_t index = 0; index < m_row_count; ++index) {
            if (m_rows[index].y <= point.y) best = &m_rows[index];
        }
    }
    row = *best;
    offset = OffsetInRow(row, point.x);
    return true;
}

// ============================================================================
// EVENEMENTS
// ============================================================================

bool TerminalView::OnEvent(const Event& event) {
    if (!m_visible || !m_enabled) return false;

    if (m_help_open && m_focused) {
        const bool pointer = event.type == EventType::MouseDown || event.type == EventType::MouseMove ||
                             event.type == EventType::MouseUp || event.type == EventType::Wheel;
        if (pointer && !m_bounds.Contains(event.position)) return false;
        if (event.type == EventType::MouseDown) SetFocus(true);
        const HelpBrowser::Action action = m_help.HandleEvent(event);
        if (action == HelpBrowser::Action::Close) {
            m_help_open = false;
        } else if (action == HelpBrowser::Action::Insert) {
            m_help_open = false;
            (void)m_input.Insert(m_help.Insertion());
        }
        return action != HelpBrowser::Action::Ignored || pointer || event.type == EventType::KeyDown;
    }

    if (event.type == EventType::MouseDown) {
        if (!m_bounds.Contains(event.position)) return false;
        SetFocus(true);
        if (m_vertical_track.Contains(event.position)) {
            m_drag_vertical = true;
            UpdateScrollFromVertical(event.position);
            return true;
        }
        if (m_horizontal_track.Contains(event.position)) {
            m_drag_horizontal = true;
            UpdateScrollFromHorizontal(event.position);
            return true;
        }
        if ((event.buttons & LEFT) == 0) return true;
        VisibleRow row;
        std::size_t offset = 0;
        if (!HitTest(event.position, row, offset)) return true;

        const std::uint64_t now = NowMs();
        const std::int32_t dx = event.position.x - m_last_click.x;
        const std::int32_t dy = event.position.y - m_last_click.y;
        const bool double_click = now - m_last_click_ms < DOUBLE_CLICK_MS && dx * dx + dy * dy < 25;
        m_last_click_ms = double_click ? 0 : now;
        m_last_click = event.position;

        if (row.input) {
            if (m_secret) return true;
            m_selection_active = false;
            if (double_click) {
                m_input.SelectWordAt(offset);
            } else {
                m_input.SetCursor(offset, event.shift);
                m_dragging_input = true;
            }
            return true;
        }
        m_input.ClearSelection();
        if (double_click) {
            SelectWordInLog(row.line, offset);
            return true;
        }
        const Mark mark{row.line, offset};
        if (event.shift && m_selection_active) {
            m_selection_caret = mark;
        } else {
            m_selection_anchor = mark;
            m_selection_caret = mark;
            m_selection_active = true;
        }
        m_dragging_log = true;
        return true;
    }

    if (event.type == EventType::MouseMove) {
        if (m_drag_vertical) {
            UpdateScrollFromVertical(event.position);
            return true;
        }
        if (m_drag_horizontal) {
            UpdateScrollFromHorizontal(event.position);
            return true;
        }
        if (m_dragging_log) {
            // Glisser au-dela du bord fait defiler le journal.
            if (event.position.y < m_text_area.y) ScrollBy(1);
            if (event.position.y >= m_text_area.Bottom() && m_scroll > 0) ScrollBy(-1);
            VisibleRow row;
            std::size_t offset = 0;
            if (HitTest(event.position, row, offset) && !row.input) {
                m_selection_caret = Mark{row.line, offset};
            }
            return true;
        }
        if (m_dragging_input) {
            VisibleRow row;
            std::size_t offset = 0;
            if (HitTest(event.position, row, offset) && row.input) m_input.SetCursor(offset, true);
            return true;
        }
        return false;
    }

    if (event.type == EventType::MouseUp) {
        const bool was_dragging = m_drag_vertical || m_drag_horizontal || m_dragging_log || m_dragging_input;
        m_drag_vertical = false;
        m_drag_horizontal = false;
        m_dragging_input = false;
        if (m_dragging_log) {
            m_dragging_log = false;
            Mark first;
            Mark last;
            if (!OrderedSelection(first, last)) m_selection_active = false;
        }
        return was_dragging;
    }

    if (event.type == EventType::Wheel && m_bounds.Contains(event.position)) {
        const std::int32_t amount = event.wheel * 3;
        if (event.shift) {
            ScrollColumnsBy(amount);
        } else {
            ScrollBy(amount);
        }
        return true;
    }

    if (!m_focused) return false;

    if (m_secret) {
        if (event.type == EventType::KeyDown) {
            if (IsKey(event, Key::Enter) || IsKey(event, Key::KP_Enter)) {
                FinishSecret(false);
                return true;
            }
            if (IsKey(event, Key::Escape)) {
                FinishSecret(true);
                return true;
            }
            // Pas d'historique ni de completion pendant une saisie masquee.
            if (IsKey(event, Key::Up) || IsKey(event, Key::Down) || IsKey(event, Key::Tab)) return true;
        }
        return m_secret_input.HandleEvent(event) != EditBuffer::Outcome::Ignored;
    }

    if (event.type == EventType::Text) {
        const std::uint32_t codepoint = event.codepoint;
        if (codepoint == '}' || codepoint == ']' || codepoint == ')') {
            TypeClosing(static_cast<char>(codepoint));
        } else if (m_input.HandleEvent(event) == EditBuffer::Outcome::Ignored) {
            return false;
        }
        m_scroll = 0;
        return true;
    }

    if (event.type != EventType::KeyDown) return false;

    if (IsKey(event, Key::Enter) || IsKey(event, Key::KP_Enter)) {
        if (event.shift || !shell::IsComplete(m_input.Text())) {
            InsertNewline();
        } else {
            Submit();
        }
        m_scroll = 0;
        return true;
    }
    if (IsKey(event, Key::Tab)) {
        HandleTab(event.shift);
        return true;
    }
    if (IsKey(event, Key::F1)) {
        OpenHelp(StringView{});
        return true;
    }
    if (IsKey(event, Key::PageUp)) {
        ScrollBy(static_cast<std::int32_t>(m_visible_rows));
        return true;
    }
    if (IsKey(event, Key::PageDown)) {
        ScrollBy(-static_cast<std::int32_t>(m_visible_rows));
        return true;
    }
    if (IsKey(event, Key::Escape)) {
        if (m_selection_active) {
            m_selection_active = false;
        } else if (m_input.HasSelection()) {
            m_input.ClearSelection();
        } else {
            m_input.Clear();
            m_recalling = false;
        }
        return true;
    }
    if (IsKey(event, Key::Up) || IsKey(event, Key::Down)) {
        const bool up = IsKey(event, Key::Up);
        // Dans une saisie de plusieurs lignes, Haut/Bas changent de ligne ;
        // depuis la premiere (derniere) ligne, ils parcourent l'historique.
        const bool moved = up ? m_input.MoveUp(event.shift) : m_input.MoveDown(event.shift);
        if (!moved && !event.shift) RecallHistory(up);
        return true;
    }
    if (event.control && !event.shift && !event.alt) {
        const std::uint32_t key = event.key | 0x20u;
        if (key == 'c') {
            String selection;
            Mark first;
            Mark last;
            if (OrderedSelection(first, last) && CopySelection(selection)) {
                runtime::Clipboard::Shared().Set(selection.View());
            } else if (m_input.HasSelection()) {
                m_input.Copy();
            } else {
                CancelInput();
            }
            return true;
        }
        if (key == 'l') {
            Clear();
            return true;
        }
    }

    const EditBuffer::Outcome outcome = m_input.HandleEvent(event);
    if (outcome == EditBuffer::Outcome::Ignored) return false;
    if (outcome == EditBuffer::Outcome::Changed) m_scroll = 0;
    return true;
}

void TerminalView::OpenHelp(StringView query) {
    m_help.Open(query);
    m_help_open = true;
}

// ============================================================================
// DESSIN
// ============================================================================

void TerminalView::DrawScrollbars(gfx::Canvas& canvas, const Theme& theme, gfx::Rect<std::int32_t> content,
                                  gfx::Rect<std::int32_t> text_area, std::uint32_t total_rows,
                                  std::int32_t max_columns) {
    const bool vertical = total_rows > m_visible_rows;
    if (vertical) {
        m_vertical_track =
            gfx::Rect<std::int32_t>{content.Right() - SCROLLBAR, text_area.y, SCROLLBAR, text_area.height};
        canvas.FillRoundedRect(m_vertical_track, SCROLLBAR / 2, theme.palette.surface_alt);
        const std::int32_t track_height = m_vertical_track.height;
        std::int32_t thumb =
            static_cast<std::int32_t>((static_cast<std::uint64_t>(track_height) * m_visible_rows) / total_rows);
        if (thumb < MIN_THUMB) thumb = MIN_THUMB;
        if (thumb > track_height) thumb = track_height;
        const std::int32_t travel = track_height - thumb;
        const std::uint32_t maximum = total_rows - m_visible_rows;
        const std::int32_t offset =
            maximum == 0 ? 0
                         : static_cast<std::int32_t>((static_cast<std::uint64_t>(maximum - m_scroll) *
                                                      static_cast<std::uint64_t>(travel)) /
                                                     maximum);
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{m_vertical_track.x, m_vertical_track.y + offset, SCROLLBAR,
                                                       thumb},
                               SCROLLBAR / 2, theme.palette.text_dim);
    } else {
        m_vertical_track = gfx::Rect<std::int32_t>{};
    }

    const bool horizontal = !m_wrap && max_columns > m_visible_columns;
    if (horizontal) {
        m_horizontal_track = gfx::Rect<std::int32_t>{text_area.x, text_area.Bottom() + 2, text_area.width, SCROLLBAR};
        canvas.FillRoundedRect(m_horizontal_track, SCROLLBAR / 2, theme.palette.surface_alt);
        std::int32_t thumb = static_cast<std::int32_t>(
            (static_cast<std::uint64_t>(m_horizontal_track.width) * static_cast<std::uint32_t>(m_visible_columns)) /
            static_cast<std::uint32_t>(max_columns));
        if (thumb < MIN_THUMB) thumb = MIN_THUMB;
        if (thumb > m_horizontal_track.width) thumb = m_horizontal_track.width;
        const std::int32_t travel = m_horizontal_track.width - thumb;
        const std::int32_t maximum = (max_columns - m_visible_columns) * m_cell_width;
        const std::int32_t offset =
            maximum == 0 ? 0 : static_cast<std::int32_t>((static_cast<std::int64_t>(m_scroll_x) * travel) / maximum);
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{m_horizontal_track.x + offset, m_horizontal_track.y, thumb,
                                                       SCROLLBAR},
                               SCROLLBAR / 2, theme.palette.text_dim);
    } else {
        m_horizontal_track = gfx::Rect<std::int32_t>{};
    }
}

void TerminalView::DrawRow(gfx::Canvas& canvas, const Theme& theme, gfx::Rect<std::int32_t> clip, std::int32_t x,
                           std::int32_t y, StringView text, const std::uint8_t* styles, std::size_t selection_start,
                           std::size_t selection_end) {
    // Fond de selection d'abord, texte par-dessus.
    if (selection_end > selection_start) {
        const std::size_t first = selection_start < text.Size() ? selection_start : text.Size();
        const std::size_t last = selection_end < text.Size() ? selection_end : text.Size();
        const auto before = static_cast<std::int32_t>(Columns(text.Sub(0, first)));
        auto width = static_cast<std::int32_t>(Columns(text.Sub(first, last - first)));
        if (selection_end > text.Size()) ++width;  // le retour a la ligne selectionne
        canvas.FillRect(gfx::Rect<std::int32_t>{x + before * m_cell_width, y, width * m_cell_width, m_cell_height},
                        theme.palette.selection);
    }
    std::size_t start = 0;
    std::int32_t column = 0;
    while (start < text.Size()) {
        const std::uint8_t style = styles != nullptr ? styles[start] : 0;
        std::size_t end = start + 1;
        while (end < text.Size() && (styles == nullptr || styles[end] == style)) ++end;
        const StringView run = text.Sub(start, end - start);
        const std::int32_t run_x = x + column * m_cell_width;
        const auto run_columns = static_cast<std::int32_t>(Columns(run));
        if (run_x < clip.Right() && run_x + run_columns * m_cell_width > clip.x) {
            canvas.DrawTextClipped(clip, run_x, y, run, StyleColor(theme, style));
        }
        column += run_columns;
        start = end;
    }
}

std::size_t TerminalView::InputRowCount(std::int32_t columns) const {
    const StringView text = m_secret ? m_secret_input.Text() : m_input.Text();
    std::size_t rows = 0;
    std::size_t line_start = 0;
    std::size_t line = 0;
    while (true) {
        std::size_t line_end = line_start;
        while (!m_secret && line_end < text.Size() && text[line_end] != '\n') ++line_end;
        if (m_secret) line_end = text.Size();
        const auto prompt = static_cast<std::int32_t>(Columns(PromptFor(line)));
        const std::int32_t available = columns - prompt > 4 ? columns - prompt : 4;
        // +1 : la place du curseur en fin de ligne.
        rows += RowsFor(Columns(text.Sub(line_start, line_end - line_start)) + 1, available);
        if (line_end >= text.Size()) break;
        line_start = line_end + 1;
        ++line;
    }
    return rows == 0 ? 1 : rows;
}

void TerminalView::DrawInput(gfx::Canvas& canvas, const Theme& theme, gfx::Rect<std::int32_t> area,
                             std::size_t rows_available) {
    const std::int32_t columns = area.width / m_cell_width;
    const EditBuffer& buffer = m_secret ? m_secret_input : m_input;
    StringView text = buffer.Text();
    String masked;
    if (m_secret) {
        // Saisie masquee : une etoile par caractere, jamais le texte.
        for (std::size_t index = 0; index < text.Size(); ++index) {
            if (!IsContinuation(text[index])) masked.PushBack('*');
        }
        text = masked.View();
    } else {
        EnsureStyles();
    }
    const auto* styles = m_secret ? nullptr : reinterpret_cast<const std::uint8_t*>(m_input_styles.ToCStr());
    const std::size_t cursor = m_secret ? Columns(StringView{text}) : buffer.Cursor();
    const std::size_t selection_start = m_secret ? 0 : buffer.SelectionStart();
    const std::size_t selection_end = m_secret ? 0 : buffer.SelectionEnd();

    // Premiere passe : rangee du curseur, pour faire defiler la saisie.
    struct Segment {
        std::size_t start;
        std::size_t end;
        std::size_t line;
        bool first;
    };
    constexpr std::size_t MAX_SEGMENTS = 512;
    static Segment segments[MAX_SEGMENTS];
    std::size_t segment_count = 0;
    std::size_t cursor_segment = 0;
    {
        std::size_t line_start = 0;
        std::size_t line = 0;
        while (segment_count < MAX_SEGMENTS) {
            std::size_t line_end = line_start;
            while (!m_secret && line_end < text.Size() && text[line_end] != '\n') ++line_end;
            if (m_secret) line_end = text.Size();
            const auto prompt = static_cast<std::int32_t>(Columns(PromptFor(line)));
            const auto available = static_cast<std::size_t>(columns - prompt > 4 ? columns - prompt : 4);
            std::size_t start = line_start;
            bool first = true;
            while (segment_count < MAX_SEGMENTS) {
                const StringView rest = text.Sub(start, line_end - start);
                std::size_t take = ByteAtColumn(rest, available);
                const bool last = start + take >= line_end;
                segments[segment_count] = Segment{start, start + take, line, first};
                if (m_secret ? true : (cursor >= start && (cursor < start + take || (last && cursor <= line_end)))) {
                    if (!m_secret) cursor_segment = segment_count;
                }
                ++segment_count;
                if (last) break;
                start += take;
                first = false;
            }
            if (line_end >= text.Size()) break;
            line_start = line_end + 1;
            ++line;
        }
    }
    if (m_secret) cursor_segment = segment_count - 1;
    if (rows_available == 0) rows_available = 1;
    if (cursor_segment < m_input_scroll) m_input_scroll = cursor_segment;
    if (cursor_segment >= m_input_scroll + rows_available) m_input_scroll = cursor_segment + 1 - rows_available;
    if (m_input_scroll + rows_available > segment_count) {
        m_input_scroll = segment_count > rows_available ? segment_count - rows_available : 0;
    }

    for (std::size_t visible = 0; visible < rows_available; ++visible) {
        const std::size_t index = m_input_scroll + visible;
        if (index >= segment_count) break;
        const Segment& segment = segments[index];
        const std::int32_t y = area.y + static_cast<std::int32_t>(visible) * m_cell_height;
        const StringView prompt = PromptFor(segment.line);
        const std::int32_t text_x = area.x + static_cast<std::int32_t>(Columns(prompt)) * m_cell_width;
        const gfx::Rect<std::int32_t> clip{area.x, y, area.width, m_cell_height};
        if (segment.first) {
            canvas.DrawTextClipped(clip, area.x, y, prompt,
                                   segment.line == 0 ? theme.palette.success : theme.palette.text_dim);
        }
        const StringView piece = text.Sub(segment.start, segment.end - segment.start);
        std::size_t local_start = 0;
        std::size_t local_end = 0;
        if (selection_end > segment.start && selection_start < segment.end + 1) {
            local_start = selection_start > segment.start ? selection_start - segment.start : 0;
            local_end = selection_end - segment.start;
        }
        DrawRow(canvas, theme, clip, text_x, y, piece, styles != nullptr ? styles + segment.start : nullptr,
                local_start, local_end);
        if (m_row_count < MAX_VISIBLE_ROWS && !m_secret) {
            m_rows[m_row_count++] = VisibleRow{true, 0, segment.start, segment.end, text_x, y};
        }
        if (index == cursor_segment && m_focused) {
            const std::size_t cursor_columns =
                m_secret ? Columns(piece) : Columns(text.Sub(segment.start, cursor - segment.start));
            const std::int32_t cursor_x = text_x + static_cast<std::int32_t>(cursor_columns) * m_cell_width;
            canvas.FillRect(gfx::Rect<std::int32_t>{cursor_x, y, 2, m_cell_height},
                            m_busy ? theme.palette.warning : theme.palette.accent);
        }
    }
}

void TerminalView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) return;

    canvas.FillRoundedRect(m_bounds, 4, theme.palette.background);
    const gfx::Rect<std::int32_t> content = m_bounds.Inset(TEXT_INSET);

    // La grille suit la police monospace du systeme : une police plus grande
    // ou plus etroite change le nombre de colonnes et de lignes visibles.
    const gfx::FontRole previous_role = canvas.GetFontRole();
    canvas.SetFontRole(gfx::FontRole::Monospace);
    m_cell_width = gfx::Canvas::CharWidth(1, gfx::FontRole::Monospace);
    m_cell_height = gfx::Canvas::LineHeight(1, gfx::FontRole::Monospace);
    if (m_cell_width < 1) m_cell_width = DEFAULT_CELL_WIDTH;
    if (m_cell_height < 1) m_cell_height = DEFAULT_CELL_HEIGHT;
    m_row_count = 0;

    if (m_help_open) {
        m_help.Draw(canvas, theme, content, m_cell_width, m_cell_height);
        canvas.SetFontRole(previous_role);
        return;
    }

    // Saisie en bas : autant de rangees que necessaire, la moitie au plus.
    const std::int32_t full_columns = content.width / m_cell_width > 1 ? content.width / m_cell_width : 1;
    const std::int32_t total_screen_rows = content.height / m_cell_height > 1 ? content.height / m_cell_height : 1;
    std::size_t input_rows = InputRowCount(full_columns);
    const auto max_input_rows = static_cast<std::size_t>(total_screen_rows / 2 > 1 ? total_screen_rows / 2 : 1);
    if (input_rows > max_input_rows) input_rows = max_input_rows;
    const std::int32_t input_height = static_cast<std::int32_t>(input_rows) * m_cell_height + 2;

    // Le calcul des barres se fait avant le texte : la zone utile depend de
    // leur presence, comme dans un terminal graphique classique.
    std::int32_t max_columns = 1;
    for (std::size_t index = 0; index < m_lines.GetSize(); ++index) {
        const auto length = static_cast<std::int32_t>(LineAt(index).columns);
        if (length > max_columns) max_columns = length;
    }
    const std::uint32_t provisional_total = TotalRows(full_columns);
    const bool needs_vertical =
        provisional_total > static_cast<std::uint32_t>((content.height - input_height) / m_cell_height);
    const bool needs_horizontal = !m_wrap && max_columns > full_columns;

    gfx::Rect<std::int32_t> text_area = content;
    text_area.height -= input_height;
    if (needs_vertical) text_area.width -= SCROLLBAR + 4;
    if (needs_horizontal) text_area.height -= SCROLLBAR + 4;
    if (text_area.width < m_cell_width) text_area.width = m_cell_width;
    if (text_area.height < m_cell_height) text_area.height = m_cell_height;
    m_text_area = text_area;

    m_visible_columns = text_area.width / m_cell_width;
    m_visible_rows = static_cast<std::uint32_t>(text_area.height / m_cell_height);
    if (m_visible_rows == 0) m_visible_rows = 1;
    m_total_rows = TotalRows(m_visible_columns);
    m_max_columns = max_columns;

    const std::uint32_t maximum = m_total_rows > m_visible_rows ? m_total_rows - m_visible_rows : 0;
    if (m_scroll > maximum) m_scroll = maximum;
    const std::int32_t maximum_x =
        max_columns > m_visible_columns ? (max_columns - m_visible_columns) * m_cell_width : 0;
    if (m_scroll_x > maximum_x) m_scroll_x = maximum_x;
    if (m_scroll_x < 0) m_scroll_x = 0;

    const std::uint32_t start = maximum - m_scroll;
    const std::uint32_t rows = m_visible_rows;

    Mark selection_first;
    Mark selection_last;
    const bool selection = OrderedSelection(selection_first, selection_last);
    const auto selection_for = [&](std::uint64_t id, std::size_t length, std::size_t& from, std::size_t& to) {
        from = 0;
        to = 0;
        if (!selection || id < selection_first.line || id > selection_last.line) return;
        from = id == selection_first.line ? selection_first.offset : 0;
        to = id == selection_last.line ? selection_last.offset : length + 1;
    };

    std::uint32_t row = 0;
    std::uint32_t drawn = 0;
    for (std::size_t index = 0; index < m_lines.GetSize() && drawn < rows; ++index) {
        const LineData& line = LineAt(index);
        const StringView text = line.text.View();
        const auto* styles = reinterpret_cast<const std::uint8_t*>(line.styles.ToCStr());
        const std::uint64_t id = m_first_id + index;
        std::size_t line_from = 0;
        std::size_t line_to = 0;
        selection_for(id, text.Size(), line_from, line_to);
        const std::uint32_t segments = m_wrap ? RowsFor(line.columns, m_visible_columns) : 1u;
        if (row + segments <= start) {
            row += segments;
            continue;
        }
        std::size_t byte = 0;
        for (std::uint32_t segment = 0; segment < segments && drawn < rows; ++segment, ++row) {
            const StringView rest = text.Sub(byte, text.Size() - byte);
            const std::size_t take =
                m_wrap ? ByteAtColumn(rest, static_cast<std::size_t>(m_visible_columns)) : rest.Size();
            if (row >= start) {
                const std::int32_t y = text_area.y + static_cast<std::int32_t>(drawn) * m_cell_height;
                const std::int32_t x = text_area.x - (m_wrap ? 0 : m_scroll_x);
                const gfx::Rect<std::int32_t> clip{text_area.x, y, text_area.width, m_cell_height};
                const bool last_segment = segment + 1 == segments;
                std::size_t from = 0;
                std::size_t to = 0;
                if (line_to > line_from && line_to > byte && line_from <= byte + take) {
                    from = line_from > byte ? line_from - byte : 0;
                    to = line_to - byte;
                    // Le retour a la ligne ne se dessine que sur le dernier morceau.
                    if (!last_segment && to > take) to = take;
                }
                DrawRow(canvas, theme, clip, x, y, rest.Sub(0, take), styles != nullptr ? styles + byte : nullptr,
                        from, to);
                if (m_row_count < MAX_VISIBLE_ROWS) {
                    m_rows[m_row_count++] = VisibleRow{false, id, byte, byte + take, x, y};
                }
                ++drawn;
            }
            byte += take;
        }
    }

    // Separation discrete entre le journal et la saisie.
    const std::int32_t input_top = content.Bottom() - input_height;
    canvas.FillRect(gfx::Rect<std::int32_t>{content.x, input_top, content.width, 1},
                    theme.palette.border.WithAlpha(90));
    m_input_area = gfx::Rect<std::int32_t>{content.x, input_top + 2, content.width, input_height - 2};
    DrawInput(canvas, theme, m_input_area, input_rows);

    DrawScrollbars(canvas, theme, content, text_area, m_total_rows, max_columns);
    canvas.SetFontRole(previous_role);
}

gfx::Size<std::int32_t> TerminalView::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{0, 0};
}

void TerminalView::SetFocus(bool focused) { Widget::SetFocus(focused); }

} /* namespace aura::ui */
