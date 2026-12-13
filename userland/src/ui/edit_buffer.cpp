#include "ui/edit_buffer.hpp"

#include "runtime/clipboard.hpp"

namespace aura::ui {

namespace {

    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;

    [[nodiscard]] bool IsContinuation(char character) {
        return (static_cast<unsigned char>(character) & 0xC0u) == 0x80u;
    }

    [[nodiscard]] bool IsWord(char character) {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
               (character >= '0' && character <= '9') || character == '_' ||
               (static_cast<unsigned char>(character) & 0x80u) != 0;  // lettres accentuees
    }

    [[nodiscard]] bool IsBlank(char character) {
        return character == ' ' || character == '\t';
    }

    [[nodiscard]] bool IsKey(const Event& event, Key key) {
        return event.key == static_cast<std::uint32_t>(key);
    }

} /* namespace */

EditBuffer::~EditBuffer() {
    if (m_secret) m_text.Wipe();
}

void EditBuffer::SetMaxLength(std::size_t length) {
    m_max_length = length == 0 ? 1 : length;
    if (m_secret) m_text.Reserve(m_max_length);
    if (m_text.GetLength() > m_max_length) {
        m_text.Truncate(Boundary(m_max_length));
        SetCursor(m_cursor);
        ClearHistory();
        Changed();
    }
}

void EditBuffer::SetSecret(bool secret) {
    m_secret = secret;
    // Toute la capacite d'un coup : les ajouts suivants ecrivent sur place,
    // sans abandonner d'ancien tampon contenant une partie du secret.
    if (m_secret) m_text.Reserve(m_max_length);
}

StringView EditBuffer::Selection() const {
    return m_text.View().Sub(SelectionStart(), SelectionEnd() - SelectionStart());
}

std::size_t EditBuffer::Boundary(std::size_t position) const {
    const StringView text = m_text.View();
    if (position >= text.Size()) return text.Size();
    while (position > 0 && IsContinuation(text[position])) --position;
    return position;
}

void EditBuffer::Changed() {
    ++m_revision;
    m_has_goal = false;
}

void EditBuffer::SetText(StringView text) {
    if (m_secret) {
        m_text.Wipe();
    } else {
        m_text.Clear();
    }
    m_cursor = 0;
    m_anchor = 0;
    const bool undo = m_undo_enabled;
    m_undo_enabled = false;  // un texte neuf n'est pas une etape annulable
    (void)Insert(text);
    m_undo_enabled = undo;
    ClearHistory();
    m_anchor = m_cursor;
    Changed();
}

void EditBuffer::Clear() {
    if (m_secret) {
        m_text.Wipe();
    } else {
        m_text.Clear();
    }
    m_cursor = 0;
    m_anchor = 0;
    ClearHistory();
    Changed();
}

void EditBuffer::Wipe() {
    m_text.Wipe();
    m_cursor = 0;
    m_anchor = 0;
    ClearHistory();
    Changed();
}

void EditBuffer::SetCursor(std::size_t position, bool extend) {
    m_cursor = Boundary(position);
    if (!extend) m_anchor = m_cursor;
    m_has_goal = false;
    m_break_group = true;
}

void EditBuffer::Select(std::size_t anchor, std::size_t cursor) {
    m_anchor = Boundary(anchor);
    m_cursor = Boundary(cursor);
    m_has_goal = false;
    m_break_group = true;
}

void EditBuffer::SelectAll() { Select(0, m_text.GetLength()); }

void EditBuffer::SelectWordAt(std::size_t position) {
    const StringView text = m_text.View();
    position = Boundary(position);
    std::size_t start = position;
    std::size_t end = position;
    if (end < text.Size() && IsWord(text[end])) {
        while (start > 0 && IsWord(text[start - 1])) --start;
        while (end < text.Size() && IsWord(text[end])) ++end;
    } else if (end < text.Size()) {
        end = Next(end);
    }
    Select(start, end);
}

std::size_t EditBuffer::Previous(std::size_t position) const {
    if (position == 0) return 0;
    --position;
    while (position > 0 && IsContinuation(m_text.View()[position])) --position;
    return position;
}

std::size_t EditBuffer::Next(std::size_t position) const {
    const StringView text = m_text.View();
    if (position >= text.Size()) return text.Size();
    ++position;
    while (position < text.Size() && IsContinuation(text[position])) ++position;
    return position;
}

std::size_t EditBuffer::PreviousWord(std::size_t position) const {
    const StringView text = m_text.View();
    while (position > 0 && !IsWord(text[position - 1])) --position;
    while (position > 0 && IsWord(text[position - 1])) --position;
    return Boundary(position);
}

std::size_t EditBuffer::NextWord(std::size_t position) const {
    const StringView text = m_text.View();
    while (position < text.Size() && !IsWord(text[position])) ++position;
    while (position < text.Size() && IsWord(text[position])) ++position;
    return Boundary(position);
}

bool EditBuffer::DeleteSelection() {
    if (!HasSelection() || m_read_only) return false;
    const std::size_t start = SelectionStart();
    Apply(start, SelectionEnd() - start, StringView{}, EditKind::Other);
    m_cursor = start;
    m_anchor = start;
    return true;
}

bool EditBuffer::Insert(StringView text) {
    if (m_read_only) return false;
    // Filtre d'abord, dans un tampon local borne : la chaine ne recoit que
    // ce qui sera vraiment garde.
    aura::kernel::lib::String filtered;
    // Reserve d'emblee (Tab compte quatre espaces) : pas de reallocation qui
    // abandonnerait une copie partielle d'un secret dans le tas.
    filtered.Reserve(text.Size() * 4 + 1);
    for (std::size_t index = 0; index < text.Size(); ++index) {
        const char character = text[index];
        if (character == '\r') continue;
        if (character == '\n') {
            filtered.PushBack(m_multiline ? '\n' : ' ');
            continue;
        }
        if (character == '\t') {
            filtered.Append("    ");
            continue;
        }
        if (static_cast<unsigned char>(character) < 0x20 || character == 0x7F) continue;
        filtered.PushBack(character);
    }

    // La selection remplacee et le texte insere forment une seule etape.
    const std::size_t start = SelectionStart();
    const std::size_t replaced = SelectionEnd() - start;
    const std::size_t remaining = m_text.GetLength() - replaced;
    std::size_t room = m_max_length > remaining ? m_max_length - remaining : 0;
    std::size_t length = filtered.GetLength();
    if (length > room) {
        length = room;
        // Couper au debut d'un point de code.
        while (length > 0 && IsContinuation(filtered.View()[length])) --length;
    }
    if (length == 0) {
        if (m_secret) filtered.Wipe();
        return DeleteSelection();
    }
    Apply(start, replaced, filtered.View().Sub(0, length), EditKind::Typing);
    if (m_secret) filtered.Wipe();
    m_cursor = start + length;
    m_anchor = m_cursor;
    return true;
}

bool EditBuffer::InsertCodepoint(std::uint32_t codepoint) {
    if (codepoint < 0x20 && codepoint != '\n' && codepoint != '\t') return false;
    if (codepoint == 0x7F || codepoint > 0x10FFFF) return false;
    aura::kernel::lib::BasicText<8> encoded;
    encoded.AppendCodepoint(codepoint);
    const bool inserted = Insert(encoded.View());
    if (m_secret) {
        volatile char* data = encoded.Data();
        for (std::size_t index = 0; index < 8; ++index) data[index] = 0;
    }
    return inserted;
}

bool EditBuffer::Backspace(bool word) {
    if (m_read_only) return false;
    if (DeleteSelection()) return true;
    if (m_cursor == 0) return false;
    const std::size_t start = word ? PreviousWord(m_cursor) : Previous(m_cursor);
    Apply(start, m_cursor - start, StringView{}, EditKind::Backspace);
    m_cursor = start;
    m_anchor = start;
    return true;
}

bool EditBuffer::Delete(bool word) {
    if (m_read_only) return false;
    if (DeleteSelection()) return true;
    if (m_cursor >= m_text.GetLength()) return false;
    const std::size_t end = word ? NextWord(m_cursor) : Next(m_cursor);
    Apply(m_cursor, end - m_cursor, StringView{}, EditKind::Delete);
    return true;
}

void EditBuffer::MoveLeft(bool extend, bool word) {
    if (!extend && HasSelection() && !word) {
        SetCursor(SelectionStart());
        return;
    }
    SetCursor(word ? PreviousWord(m_cursor) : Previous(m_cursor), extend);
}

void EditBuffer::MoveRight(bool extend, bool word) {
    if (!extend && HasSelection() && !word) {
        SetCursor(SelectionEnd());
        return;
    }
    SetCursor(word ? NextWord(m_cursor) : Next(m_cursor), extend);
}

void EditBuffer::MoveHome(bool extend) {
    // Debut « intelligent » : d'abord le premier caractere non blanc (la
    // ligne indentee), puis la colonne 0 au second appui.
    const std::size_t start = LineStart(m_cursor);
    std::size_t text_start = start;
    const StringView text = m_text.View();
    while (text_start < text.Size() && IsBlank(text[text_start])) ++text_start;
    SetCursor(m_cursor == text_start ? start : text_start, extend);
}

void EditBuffer::MoveEnd(bool extend) { SetCursor(LineEnd(m_cursor), extend); }

bool EditBuffer::MoveUp(bool extend) {
    const std::size_t start = LineStart(m_cursor);
    if (start == 0) return false;
    const std::size_t column = m_has_goal ? m_goal_column : Column(m_cursor);
    const std::size_t previous = LineStart(start - 1);
    SetCursor(PositionInLine(previous, column), extend);
    m_goal_column = column;
    m_has_goal = true;
    return true;
}

bool EditBuffer::MoveDown(bool extend) {
    const std::size_t end = LineEnd(m_cursor);
    if (end >= m_text.GetLength()) return false;
    const std::size_t column = m_has_goal ? m_goal_column : Column(m_cursor);
    SetCursor(PositionInLine(end + 1, column), extend);
    m_goal_column = column;
    m_has_goal = true;
    return true;
}

std::size_t EditBuffer::LineStart(std::size_t position) const {
    const StringView text = m_text.View();
    if (position > text.Size()) position = text.Size();
    while (position > 0 && text[position - 1] != '\n') --position;
    return position;
}

std::size_t EditBuffer::LineEnd(std::size_t position) const {
    const StringView text = m_text.View();
    while (position < text.Size() && text[position] != '\n') ++position;
    return position;
}

std::size_t EditBuffer::LineIndex(std::size_t position) const {
    const StringView text = m_text.View();
    std::size_t line = 0;
    for (std::size_t index = 0; index < position && index < text.Size(); ++index) {
        if (text[index] == '\n') ++line;
    }
    return line;
}

std::size_t EditBuffer::LineCount() const { return LineIndex(m_text.GetLength()) + 1; }

std::size_t EditBuffer::LineStartAt(std::size_t line) const {
    const StringView text = m_text.View();
    std::size_t position = 0;
    while (line > 0 && position < text.Size()) {
        if (text[position] == '\n') --line;
        ++position;
    }
    return line == 0 ? position : text.Size();
}

std::size_t EditBuffer::Column(std::size_t position) const {
    const StringView text = m_text.View();
    std::size_t column = 0;
    for (std::size_t index = LineStart(position); index < position && index < text.Size(); ++index) {
        if (!IsContinuation(text[index])) ++column;
    }
    return column;
}

std::size_t EditBuffer::PositionInLine(std::size_t line_start, std::size_t column) const {
    const StringView text = m_text.View();
    std::size_t position = line_start;
    while (column > 0 && position < text.Size() && text[position] != '\n') {
        position = Next(position);
        --column;
    }
    return position;
}

void EditBuffer::Copy() const {
    if (m_secret || !HasSelection()) return;
    runtime::Clipboard::Shared().Set(Selection());
}

bool EditBuffer::Cut() {
    if (m_secret || !HasSelection() || m_read_only) return false;
    Copy();
    return DeleteSelection();
}

bool EditBuffer::Paste() {
    const StringView text = runtime::Clipboard::Shared().Get();
    if (text.Empty()) return false;
    return Insert(text);
}

EditBuffer::Outcome EditBuffer::HandleEvent(const Event& event) {
    if (event.type == EventType::Text) {
        if (event.codepoint < 0x20 || event.codepoint == 0x7F) return Outcome::Ignored;
        return InsertCodepoint(event.codepoint) ? Outcome::Changed : Outcome::Ignored;
    }
    if (event.type != EventType::KeyDown) return Outcome::Ignored;

    const bool shift = event.shift;
    const bool control = event.control;
    if (IsKey(event, Key::Left)) {
        MoveLeft(shift, control);
        return Outcome::Moved;
    }
    if (IsKey(event, Key::Right)) {
        MoveRight(shift, control);
        return Outcome::Moved;
    }
    if (IsKey(event, Key::Home)) {
        if (control) {
            SetCursor(0, shift);
        } else {
            MoveHome(shift);
        }
        return Outcome::Moved;
    }
    if (IsKey(event, Key::End)) {
        if (control) {
            SetCursor(m_text.GetLength(), shift);
        } else {
            MoveEnd(shift);
        }
        return Outcome::Moved;
    }
    if (m_multiline && IsKey(event, Key::Up)) {
        return MoveUp(shift) ? Outcome::Moved : Outcome::Ignored;
    }
    if (m_multiline && IsKey(event, Key::Down)) {
        return MoveDown(shift) ? Outcome::Moved : Outcome::Ignored;
    }
    if (IsKey(event, Key::Backspace)) {
        // Le retour arriere sur un champ vide est « consomme » quand meme :
        // il ne doit pas declencher d'action ailleurs.
        return Backspace(control) ? Outcome::Changed : Outcome::Moved;
    }
    if (IsKey(event, Key::Delete)) {
        return Delete(control) ? Outcome::Changed : Outcome::Moved;
    }
    if (control && !event.alt) {
        const std::uint32_t key = event.key | 0x20u;  // lettre en minuscule
        if (key == 'a' && !shift) {
            SelectAll();
            return Outcome::Moved;
        }
        if (key == 'c') {
            if (!HasSelection() || m_secret) return Outcome::Ignored;
            Copy();
            return Outcome::Moved;
        }
        if (key == 'x') {
            return Cut() ? Outcome::Changed : Outcome::Ignored;
        }
        if (key == 'v') {
            return Paste() ? Outcome::Changed : Outcome::Moved;
        }
        if (m_undo_enabled && key == 'z') {
            const bool done = shift ? Redo() : Undo();
            return done ? Outcome::Changed : Outcome::Moved;
        }
        if (m_undo_enabled && key == 'y') {
            return Redo() ? Outcome::Changed : Outcome::Moved;
        }
    }
    return Outcome::Ignored;
}

// ============================================================================
// ANNULER / RETABLIR
// ============================================================================

void EditBuffer::SetUndoEnabled(bool enabled) {
    m_undo_enabled = enabled && !m_secret;
    if (!m_undo_enabled) ClearHistory();
}

void EditBuffer::ClearHistory() {
    m_undo.Clear();
    m_redo.Clear();
    m_undo_bytes = 0;
    m_break_group = true;
}

void EditBuffer::Apply(std::size_t start, std::size_t length, StringView text, EditKind kind) {
    if (m_undo_enabled && !m_secret) Record(start, m_text.View().Sub(start, length), text, kind);
    if (length != 0) m_text.Erase(start, length);
    if (!text.Empty()) m_text.Insert(start, text);
    Changed();
}

void EditBuffer::Record(std::size_t start, StringView removed, StringView inserted, EditKind kind) {
    m_redo.Clear();
    if (!m_break_group && !m_undo.IsEmpty()) {
        EditRecord& last = m_undo.back();
        bool newline = false;
        for (std::size_t index = 0; index < inserted.Size(); ++index) newline = newline || inserted[index] == '\n';
        // Frappe continue : meme mot, sans retour a la ligne. Un espace apres
        // un mot ouvre une nouvelle etape (on annule mot par mot).
        const bool word_break = !inserted.Empty() && inserted[0] == ' ' && !last.inserted.IsEmpty() &&
                                last.inserted[last.inserted.GetLength() - 1] != ' ';
        if (kind == EditKind::Typing && last.kind == EditKind::Typing && removed.Empty() && !newline &&
            !word_break && last.position + last.inserted.GetLength() == start) {
            last.inserted.Append(inserted);
            m_undo_bytes += inserted.Size();
            TrimHistory();
            return;
        }
        if (kind == EditKind::Backspace && last.kind == EditKind::Backspace && inserted.Empty() &&
            start + removed.Size() == last.position) {
            String merged{removed};
            merged.Append(last.removed.View());
            last.removed = static_cast<String&&>(merged);
            last.position = start;
            m_undo_bytes += removed.Size();
            TrimHistory();
            return;
        }
        if (kind == EditKind::Delete && last.kind == EditKind::Delete && inserted.Empty() && start == last.position) {
            last.removed.Append(removed);
            m_undo_bytes += removed.Size();
            TrimHistory();
            return;
        }
    }
    EditRecord record;
    record.position = start;
    record.removed = String{removed};
    record.inserted = String{inserted};
    record.cursor_before = m_cursor;
    record.anchor_before = m_anchor;
    record.kind = kind;
    m_undo_bytes += removed.Size() + inserted.Size();
    m_undo.PushBack(static_cast<EditRecord&&>(record));
    m_break_group = kind == EditKind::Other;
    TrimHistory();
}

void EditBuffer::TrimHistory() {
    while (m_undo.GetSize() > 1 && (m_undo.GetSize() > MAX_UNDO || m_undo_bytes > MAX_UNDO_BYTES)) {
        const std::size_t bytes = m_undo[0].removed.GetLength() + m_undo[0].inserted.GetLength();
        m_undo_bytes = m_undo_bytes > bytes ? m_undo_bytes - bytes : 0;
        for (std::size_t index = 1; index < m_undo.GetSize(); ++index) {
            m_undo[index - 1] = static_cast<EditRecord&&>(m_undo[index]);
        }
        m_undo.PopBack();
    }
}

bool EditBuffer::Undo() {
    if (m_undo.IsEmpty() || m_read_only) return false;
    EditRecord record = static_cast<EditRecord&&>(m_undo.back());
    m_undo.PopBack();
    const std::size_t bytes = record.removed.GetLength() + record.inserted.GetLength();
    m_undo_bytes = m_undo_bytes > bytes ? m_undo_bytes - bytes : 0;
    if (!record.inserted.IsEmpty()) m_text.Erase(record.position, record.inserted.GetLength());
    if (!record.removed.IsEmpty()) m_text.Insert(record.position, record.removed.View());
    const std::size_t size = m_text.GetLength();
    m_cursor = Boundary(record.cursor_before > size ? size : record.cursor_before);
    m_anchor = Boundary(record.anchor_before > size ? size : record.anchor_before);
    m_redo.PushBack(static_cast<EditRecord&&>(record));
    Changed();
    m_break_group = true;
    return true;
}

bool EditBuffer::Redo() {
    if (m_redo.IsEmpty() || m_read_only) return false;
    EditRecord record = static_cast<EditRecord&&>(m_redo.back());
    m_redo.PopBack();
    if (!record.removed.IsEmpty()) m_text.Erase(record.position, record.removed.GetLength());
    if (!record.inserted.IsEmpty()) m_text.Insert(record.position, record.inserted.View());
    m_cursor = record.position + record.inserted.GetLength();
    m_anchor = m_cursor;
    m_undo_bytes += record.removed.GetLength() + record.inserted.GetLength();
    m_undo.PushBack(static_cast<EditRecord&&>(record));
    Changed();
    m_break_group = true;
    return true;
}

bool EditBuffer::Replace(std::size_t start, std::size_t end, StringView text) {
    if (m_read_only) return false;
    const std::size_t size = m_text.GetLength();
    if (end > size) end = size;
    if (start > end) start = end;
    start = Boundary(start);
    end = Boundary(end);
    if (size - (end - start) + text.Size() > m_max_length) return false;
    m_break_group = true;
    Apply(start, end - start, text, EditKind::Other);
    m_cursor = start + text.Size();
    m_anchor = m_cursor;
    m_break_group = true;
    return true;
}

// ============================================================================
// OPERATIONS SUR LES LIGNES
// ============================================================================

namespace {

    [[nodiscard]] bool IsBlankLine(StringView line) {
        for (std::size_t index = 0; index < line.Size(); ++index) {
            if (!IsBlank(line[index])) return false;
        }
        return true;
    }

    [[nodiscard]] std::size_t Leading(StringView line) {
        std::size_t count = 0;
        while (count < line.Size() && IsBlank(line[count])) ++count;
        return count;
    }

} /* namespace */

void EditBuffer::SelectedLines(std::size_t& first, std::size_t& last) const {
    const std::size_t start = SelectionStart();
    std::size_t end = SelectionEnd();
    // Une selection de lignes entieres finit au debut de la suivante : celle-ci
    // n'est pas concernee.
    if (end > start && m_text.View()[end - 1] == '\n') --end;
    first = LineStart(start);
    last = LineEnd(end);
}

template <typename Transform>
bool EditBuffer::RewriteLines(Transform&& transform, bool) {
    if (m_read_only) return false;
    std::size_t first = 0;
    std::size_t last = 0;
    SelectedLines(first, last);
    const StringView block = m_text.View().Sub(first, last - first);
    String rewritten;
    rewritten.Reserve(block.Size() + 64);
    std::size_t line_start = 0;
    while (true) {
        std::size_t line_end = line_start;
        while (line_end < block.Size() && block[line_end] != '\n') ++line_end;
        transform(block.Sub(line_start, line_end - line_start), rewritten);
        if (line_end >= block.Size()) break;
        rewritten.PushBack('\n');
        line_start = line_end + 1;
    }
    if (rewritten.View() == block) return false;

    const bool selection = HasSelection();
    const std::size_t offset = m_cursor - first;
    const auto delta = static_cast<std::int64_t>(rewritten.GetLength()) - static_cast<std::int64_t>(block.Size());
    if (!Replace(first, last, rewritten.View())) return false;
    if (selection) {
        // Les lignes touchees restent selectionnees : on peut enchainer.
        Select(first, first + rewritten.GetLength());
    } else {
        std::int64_t moved = static_cast<std::int64_t>(offset) + delta;
        if (moved < 0) moved = 0;
        if (moved > static_cast<std::int64_t>(rewritten.GetLength())) moved = static_cast<std::int64_t>(rewritten.GetLength());
        SetCursor(first + static_cast<std::size_t>(moved));
    }
    return true;
}

bool EditBuffer::IndentLines(StringView unit) {
    std::size_t first = 0;
    std::size_t last = 0;
    SelectedLines(first, last);
    bool multiple = false;
    for (std::size_t index = first; index < last; ++index) multiple = multiple || m_text.View()[index] == '\n';
    return RewriteLines(
        [&](StringView line, String& out) {
            if (!multiple || !IsBlankLine(line)) out.Append(unit);
            out.Append(line);
        },
        true);
}

bool EditBuffer::DedentLines(std::size_t width) {
    return RewriteLines(
        [&](StringView line, String& out) {
            std::size_t skip = 0;
            if (!line.Empty() && line[0] == '\t') {
                skip = 1;
            } else {
                while (skip < width && skip < line.Size() && line[skip] == ' ') ++skip;
            }
            out.Append(line.Sub(skip, line.Size() - skip));
        },
        true);
}

bool EditBuffer::CommentLines(StringView prefix) {
    if (prefix.Empty()) return false;
    std::size_t first = 0;
    std::size_t last = 0;
    SelectedLines(first, last);
    // Indentation minimale des lignes non vides : les marques s'alignent.
    std::size_t minimum = static_cast<std::size_t>(-1);
    bool any = false;
    const StringView block = m_text.View().Sub(first, last - first);
    std::size_t line_start = 0;
    while (line_start <= block.Size()) {
        std::size_t line_end = line_start;
        while (line_end < block.Size() && block[line_end] != '\n') ++line_end;
        const StringView line = block.Sub(line_start, line_end - line_start);
        if (!IsBlankLine(line)) {
            any = true;
            const std::size_t lead = Leading(line);
            if (lead < minimum) minimum = lead;
        }
        line_start = line_end + 1;
    }
    if (!any) minimum = 0;
    return RewriteLines(
        [&](StringView line, String& out) {
            if (any && IsBlankLine(line)) {
                out.Append(line);
                return;
            }
            const std::size_t at = minimum < line.Size() ? minimum : line.Size();
            out.Append(line.Sub(0, at));
            out.Append(prefix);
            out.PushBack(' ');
            out.Append(line.Sub(at, line.Size() - at));
        },
        true);
}

bool EditBuffer::UncommentLines(StringView prefix) {
    if (prefix.Empty()) return false;
    return RewriteLines(
        [&](StringView line, String& out) {
            const std::size_t lead = Leading(line);
            const StringView rest = line.Sub(lead, line.Size() - lead);
            if (!rest.StartsWith(prefix)) {
                out.Append(line);
                return;
            }
            std::size_t skip = prefix.Size();
            if (skip < rest.Size() && rest[skip] == ' ') ++skip;
            out.Append(line.Sub(0, lead));
            out.Append(rest.Sub(skip, rest.Size() - skip));
        },
        true);
}

bool EditBuffer::LinesCommented(StringView prefix) const {
    if (prefix.Empty()) return false;
    std::size_t first = 0;
    std::size_t last = 0;
    SelectedLines(first, last);
    const StringView block = m_text.View().Sub(first, last - first);
    bool any = false;
    std::size_t line_start = 0;
    while (line_start <= block.Size()) {
        std::size_t line_end = line_start;
        while (line_end < block.Size() && block[line_end] != '\n') ++line_end;
        const StringView line = block.Sub(line_start, line_end - line_start);
        if (!IsBlankLine(line)) {
            const std::size_t lead = Leading(line);
            if (!line.Sub(lead, line.Size() - lead).StartsWith(prefix)) return false;
            any = true;
        }
        line_start = line_end + 1;
    }
    return any;
}

bool EditBuffer::ToggleComment(StringView prefix) {
    return LinesCommented(prefix) ? UncommentLines(prefix) : CommentLines(prefix);
}

} /* namespace aura::ui */
