#include "doc/document.hpp"

#include "kernel/memory.hpp"

namespace aura::doc {

namespace {

    constexpr Cp MIN_PAGE_SIDE = 72 * POINT;      // 1 pouce
    constexpr Cp MAX_PAGE_SIDE = 14400 * POINT;   // 200 pouces (limite PDF)

    [[nodiscard]] Cp ClampSide(Cp value) {
        if (value < MIN_PAGE_SIDE) return MIN_PAGE_SIDE;
        if (value > MAX_PAGE_SIDE) return MAX_PAGE_SIDE;
        return value;
    }

    [[nodiscard]] bool IsSpace(char character) { return character == ' ' || character == '\t'; }

    [[nodiscard]] bool IsWordByte(char character) {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
               (character >= '0' && character <= '9') || character == '_' ||
               (static_cast<unsigned char>(character) & 0x80u) != 0;
    }

    [[nodiscard]] std::size_t PreviousBoundary(StringView text, std::size_t offset) {
        if (offset == 0) return 0;
        --offset;
        while (offset > 0 && IsContinuation(text[offset])) --offset;
        return offset;
    }

    [[nodiscard]] std::size_t NextBoundary(StringView text, std::size_t offset) {
        if (offset >= text.Size()) return text.Size();
        ++offset;
        while (offset < text.Size() && IsContinuation(text[offset])) ++offset;
        return offset;
    }

    void EraseIn(Paragraph& paragraph, std::size_t start, std::size_t end) {
        if (end > paragraph.text.GetLength()) end = paragraph.text.GetLength();
        if (start >= end) return;
        paragraph.text.Erase(start, end - start);
        if (paragraph.styles.GetLength() >= end) {
            paragraph.styles.Erase(start, end - start);
        } else if (paragraph.styles.GetLength() > start) {
            paragraph.styles.Truncate(start);
        }
    }

    void Append(Paragraph& target, const Paragraph& source) {
        const std::size_t room = MAX_PARAGRAPH > target.Size() ? MAX_PARAGRAPH - target.Size() : 0;
        std::size_t length = source.Size() < room ? source.Size() : room;
        while (length > 0 && length < source.Size() && IsContinuation(source.text[length])) --length;
        target.text.Append(source.text.View().Sub(0, length));
        target.styles.Append(source.styles.View().Sub(0, length < source.styles.GetLength() ? length : source.styles.GetLength()));
        while (target.styles.GetLength() < target.text.GetLength()) target.styles.PushBack('\0');
    }

    void RemoveBlocks(Vector<Block>& blocks, std::size_t index, std::size_t count) {
        if (count == 0 || index >= blocks.GetSize()) return;
        if (index + count > blocks.GetSize()) count = blocks.GetSize() - index;
        for (std::size_t source = index + count; source < blocks.GetSize(); ++source) {
            blocks[source - count] = static_cast<Block&&>(blocks[source]);
        }
        for (std::size_t step = 0; step < count; ++step) blocks.PopBack();
    }

    void InsertBlock(Vector<Block>& blocks, std::size_t index, Block&& block) {
        if (index > blocks.GetSize()) index = blocks.GetSize();
        blocks.PushBack(Block{});
        for (std::size_t target = blocks.GetSize() - 1; target > index; --target) {
            blocks[target] = static_cast<Block&&>(blocks[target - 1]);
        }
        blocks[index] = static_cast<Block&&>(block);
    }

    [[nodiscard]] Block ParagraphBlock(ParagraphKind kind = ParagraphKind::Normal) {
        Block block;
        block.kind = BlockKind::Paragraph;
        block.paragraph.kind = kind;
        return block;
    }

} /* namespace */

bool IsContinuation(char character) { return (static_cast<unsigned char>(character) & 0xC0u) == 0x80u; }

std::uint32_t DecodeUtf8(StringView text, std::size_t& index) {
    const auto first = static_cast<unsigned char>(text[index++]);
    if (first < 0x80) return first;
    std::uint32_t codepoint = 0;
    std::size_t extra = 0;
    if ((first & 0xE0u) == 0xC0u) {
        codepoint = first & 0x1Fu;
        extra = 1;
    } else if ((first & 0xF0u) == 0xE0u) {
        codepoint = first & 0x0Fu;
        extra = 2;
    } else if ((first & 0xF8u) == 0xF0u) {
        codepoint = first & 0x07u;
        extra = 3;
    } else {
        return 0xFFFD;
    }
    for (std::size_t step = 0; step < extra; ++step) {
        if (index >= text.Size() || !IsContinuation(text[index])) return 0xFFFD;
        codepoint = (codepoint << 6) | (static_cast<unsigned char>(text[index++]) & 0x3Fu);
    }
    return codepoint;
}

bool Before(const Position& left, const Position& right) {
    if (left.block != right.block) return left.block < right.block;
    if (left.cell != right.cell) return left.cell < right.cell;
    return left.offset < right.offset;
}

// ============================================================================
// PAGE ET STYLES
// ============================================================================

const char* PageFormatName(PageFormat format) {
    switch (format) {
    case PageFormat::A4: return "A4";
    case PageFormat::A3: return "A3";
    case PageFormat::A5: return "A5";
    case PageFormat::Letter: return "Letter";
    case PageFormat::Legal: return "Legal";
    case PageFormat::Custom: break;
    }
    return "Personnalise";
}

void StandardPageSize(PageFormat format, Cp& width, Cp& height) {
    switch (format) {
    case PageFormat::A3: width = 84189; height = 119055; return;   // 297 x 420 mm
    case PageFormat::A5: width = 41953; height = 59528; return;    // 148 x 210 mm
    case PageFormat::Letter: width = 61200; height = 79200; return; // 8,5 x 11 po
    case PageFormat::Legal: width = 61200; height = 100800; return; // 8,5 x 14 po
    case PageFormat::A4:
    case PageFormat::Custom: break;
    }
    width = 59528;  // 210 x 297 mm
    height = 84189;
}

Cp PageWidth(const PageSetup& setup) {
    Cp width = 0;
    Cp height = 0;
    if (setup.format == PageFormat::Custom) {
        width = ClampSide(setup.custom_width);
        height = ClampSide(setup.custom_height);
    } else {
        StandardPageSize(setup.format, width, height);
    }
    return setup.landscape ? height : width;
}

Cp PageHeight(const PageSetup& setup) {
    Cp width = 0;
    Cp height = 0;
    if (setup.format == PageFormat::Custom) {
        width = ClampSide(setup.custom_width);
        height = ClampSide(setup.custom_height);
    } else {
        StandardPageSize(setup.format, width, height);
    }
    return setup.landscape ? width : height;
}

const char* ParagraphKindName(ParagraphKind kind) {
    switch (kind) {
    case ParagraphKind::Title: return "Titre";
    case ParagraphKind::Heading1: return "Titre 1";
    case ParagraphKind::Heading2: return "Titre 2";
    case ParagraphKind::Heading3: return "Titre 3";
    case ParagraphKind::Quote: return "Citation";
    case ParagraphKind::Code: return "Code";
    case ParagraphKind::Normal: break;
    }
    return "Normal";
}

std::uint8_t OutlineLevel(ParagraphKind kind) {
    switch (kind) {
    case ParagraphKind::Heading1: return 1;
    case ParagraphKind::Heading2: return 2;
    case ParagraphKind::Heading3: return 3;
    default: return 0;
    }
}

ParagraphLook LookOf(ParagraphKind kind) {
    ParagraphLook look;
    switch (kind) {
    case ParagraphKind::Title:
        look.size = 26 * POINT;
        look.flags = style::BOLD;
        look.color = 0x1F3864FFu;
        look.space_after = 12 * POINT;
        break;
    case ParagraphKind::Heading1:
        look.size = 18 * POINT;
        look.flags = style::BOLD;
        look.color = 0x1F4E79FFu;
        look.space_before = 18 * POINT;
        look.space_after = 6 * POINT;
        break;
    case ParagraphKind::Heading2:
        look.size = 14 * POINT;
        look.flags = style::BOLD;
        look.color = 0x2E74B5FFu;
        look.space_before = 12 * POINT;
        look.space_after = 4 * POINT;
        break;
    case ParagraphKind::Heading3:
        look.size = 12 * POINT;
        look.flags = style::BOLD;
        look.color = 0x1F4E79FFu;
        look.space_before = 10 * POINT;
        look.space_after = 4 * POINT;
        break;
    case ParagraphKind::Quote:
        look.font = FontFamily::Serif;
        look.flags = style::ITALIC;
        look.color = 0x555555FFu;
        look.indent = 24 * POINT;
        look.bar = true;
        look.space_before = 4 * POINT;
        look.space_after = 8 * POINT;
        break;
    case ParagraphKind::Code:
        look.font = FontFamily::Mono;
        look.size = 10 * POINT;
        look.background = 0xF2F2F2FFu;
        look.space_after = 6 * POINT;
        break;
    case ParagraphKind::Normal: break;
    }
    return look;
}

std::uint8_t Paragraph::StyleAt(std::size_t offset) const {
    return offset < styles.GetLength() ? static_cast<std::uint8_t>(styles[offset]) : 0;
}

// ============================================================================
// IMAGES
// ============================================================================

Picture& Picture::operator=(Picture&& other) noexcept {
    if (this != &other) {
        if (m_rgba != nullptr) free(m_rgba);
        m_id = other.m_id;
        m_width = other.m_width;
        m_height = other.m_height;
        m_rgba = other.m_rgba;
        other.m_rgba = nullptr;
        other.m_width = 0;
        other.m_height = 0;
    }
    return *this;
}

Picture::~Picture() {
    if (m_rgba != nullptr) free(m_rgba);
}

bool Picture::HasAlpha() const {
    const std::size_t count = static_cast<std::size_t>(m_width) * m_height;
    for (std::size_t index = 0; index < count; ++index) {
        if (m_rgba[index * 4 + 3] != 0xFF) return true;
    }
    return false;
}

// ============================================================================
// DOCUMENT
// ============================================================================

Document::Document() { Reset(); }

void Document::Reset() {
    blocks.Clear();
    styles.Clear();
    pictures.Clear();
    title.Clear();
    page = PageSetup{};
    styles.PushBack(CharStyle{});
    blocks.PushBack(ParagraphBlock());
}

std::uint8_t Document::Intern(const CharStyle& style) {
    for (std::size_t index = 0; index < styles.GetSize(); ++index) {
        if (styles[index] == style) return static_cast<std::uint8_t>(index);
    }
    if (styles.GetSize() >= MAX_STYLES) return 0;
    styles.PushBack(style);
    return static_cast<std::uint8_t>(styles.GetSize() - 1);
}

const CharStyle& Document::Style(std::uint8_t index) const {
    return index < styles.GetSize() ? styles[index] : styles[0];
}

void Document::Resolve(const Paragraph& paragraph, std::uint8_t index, FontFamily& font, Cp& size,
                       std::uint8_t& flags, std::uint32_t& color, std::uint32_t& highlight) const {
    const ParagraphLook look = LookOf(paragraph.kind);
    const CharStyle& character = Style(index);
    font = character.font != FontFamily::Default ? character.font : look.font;
    size = character.size > 0 ? character.size : look.size;
    flags = static_cast<std::uint8_t>(character.flags | look.flags);
    color = character.color != 0 ? character.color : look.color;
    highlight = character.highlight;
}

std::uint32_t Document::AddPicture(std::uint32_t width, std::uint32_t height, std::uint8_t* rgba, std::uint32_t id) {
    if (rgba == nullptr) return 0;
    if (width == 0 || height == 0 || width > MAX_PICTURE_SIDE || height > MAX_PICTURE_SIDE ||
        static_cast<std::uint64_t>(width) * height > MAX_PICTURE_PIXELS || pictures.GetSize() >= MAX_PICTURES ||
        (id != 0 && FindPicture(id) != nullptr)) {
        free(rgba);
        return 0;
    }
    if (id == 0) {
        id = 1;
        for (const Picture& picture : pictures) {
            if (picture.Id() >= id) id = picture.Id() + 1;
        }
    }
    pictures.PushBack(Picture{id, width, height, rgba});
    return id;
}

const Picture* Document::FindPicture(std::uint32_t id) const {
    for (const Picture& picture : pictures) {
        if (picture.Id() == id) return &picture;
    }
    return nullptr;
}

Paragraph* Document::ParagraphAt(const Position& position) {
    if (position.block >= blocks.GetSize()) return nullptr;
    Block& block = blocks[position.block];
    if (block.kind == BlockKind::Paragraph) return &block.paragraph;
    if (block.kind == BlockKind::Table && position.cell < block.table.cells.GetSize()) {
        return &block.table.cells[position.cell];
    }
    return nullptr;
}

const Paragraph* Document::ParagraphAt(const Position& position) const {
    return const_cast<Document*>(this)->ParagraphAt(position);
}

Position Document::Clamp(Position position) const {
    if (blocks.IsEmpty()) return Position{};
    if (position.block >= blocks.GetSize()) return End();
    const Block& block = blocks[position.block];
    if (block.kind == BlockKind::Table) {
        if (block.table.cells.IsEmpty()) return Position{position.block, 0, 0};
        if (position.cell >= block.table.cells.GetSize()) {
            position.cell = static_cast<std::uint32_t>(block.table.cells.GetSize() - 1);
        }
    } else {
        position.cell = 0;
    }
    const Paragraph* paragraph = ParagraphAt(position);
    if (paragraph == nullptr) {
        position.offset = 0;
        return position;
    }
    std::size_t offset = position.offset;
    if (offset > paragraph->Size()) offset = paragraph->Size();
    while (offset > 0 && offset < paragraph->Size() && IsContinuation(paragraph->text[offset])) --offset;
    position.offset = static_cast<std::uint32_t>(offset);
    return position;
}

Position Document::End() const {
    if (blocks.IsEmpty()) return Position{};
    const auto last = static_cast<std::uint32_t>(blocks.GetSize() - 1);
    const Block& block = blocks[last];
    if (block.kind == BlockKind::Paragraph) return Position{last, 0, static_cast<std::uint32_t>(block.paragraph.Size())};
    if (block.kind == BlockKind::Table && !block.table.cells.IsEmpty()) {
        const auto cell = static_cast<std::uint32_t>(block.table.cells.GetSize() - 1);
        return Position{last, cell, static_cast<std::uint32_t>(block.table.cells[cell].Size())};
    }
    return Position{last, 0, 0};
}

std::size_t Document::TextSize() const {
    std::size_t size = 0;
    for (const Block& block : blocks) {
        if (block.kind == BlockKind::Paragraph) size += block.paragraph.Size() + 1;
        for (const Paragraph& cell : block.table.cells) size += cell.Size() + 1;
    }
    return size;
}

std::size_t Document::WordCount() const {
    std::size_t words = 0;
    const auto count = [&](const Paragraph& paragraph) {
        bool inside = false;
        for (std::size_t index = 0; index < paragraph.Size(); ++index) {
            const bool space = IsSpace(paragraph.text[index]);
            if (!space && !inside) ++words;
            inside = !space;
        }
    };
    for (const Block& block : blocks) {
        if (block.kind == BlockKind::Paragraph) count(block.paragraph);
        for (const Paragraph& cell : block.table.cells) count(cell);
    }
    return words;
}

Position Document::Next(const Position& position) const {
    const Position at = Clamp(position);
    const Paragraph* paragraph = ParagraphAt(at);
    if (paragraph != nullptr && at.offset < paragraph->Size()) {
        return Position{at.block, at.cell, static_cast<std::uint32_t>(NextBoundary(paragraph->text.View(), at.offset))};
    }
    const Block& block = blocks[at.block];
    if (block.kind == BlockKind::Table && at.cell + 1 < block.table.cells.GetSize()) {
        return Position{at.block, at.cell + 1, 0};
    }
    if (at.block + 1 < blocks.GetSize()) return Position{at.block + 1, 0, 0};
    return at;
}

Position Document::Previous(const Position& position) const {
    const Position at = Clamp(position);
    const Paragraph* paragraph = ParagraphAt(at);
    if (paragraph != nullptr && at.offset > 0) {
        return Position{at.block, at.cell, static_cast<std::uint32_t>(PreviousBoundary(paragraph->text.View(), at.offset))};
    }
    const Block& block = blocks[at.block];
    if (block.kind == BlockKind::Table && at.cell > 0) {
        return Position{at.block, at.cell - 1, static_cast<std::uint32_t>(block.table.cells[at.cell - 1].Size())};
    }
    if (at.block == 0) return at;
    const std::uint32_t previous = at.block - 1;
    const Block& before = blocks[previous];
    if (before.kind == BlockKind::Paragraph) return Position{previous, 0, static_cast<std::uint32_t>(before.paragraph.Size())};
    if (before.kind == BlockKind::Table && !before.table.cells.IsEmpty()) {
        const auto cell = static_cast<std::uint32_t>(before.table.cells.GetSize() - 1);
        return Position{previous, cell, static_cast<std::uint32_t>(before.table.cells[cell].Size())};
    }
    return Position{previous, 0, 0};
}

Position Document::NextWord(const Position& position) const {
    const Position at = Clamp(position);
    const Paragraph* paragraph = ParagraphAt(at);
    if (paragraph == nullptr || at.offset >= paragraph->Size()) return Next(at);
    std::size_t offset = at.offset;
    const StringView text = paragraph->text.View();
    while (offset < text.Size() && !IsWordByte(text[offset])) ++offset;
    while (offset < text.Size() && IsWordByte(text[offset])) ++offset;
    return Position{at.block, at.cell, static_cast<std::uint32_t>(offset)};
}

Position Document::PreviousWord(const Position& position) const {
    const Position at = Clamp(position);
    const Paragraph* paragraph = ParagraphAt(at);
    if (paragraph == nullptr || at.offset == 0) return Previous(at);
    std::size_t offset = at.offset;
    const StringView text = paragraph->text.View();
    while (offset > 0 && !IsWordByte(text[offset - 1])) --offset;
    while (offset > 0 && IsWordByte(text[offset - 1])) --offset;
    return Position{at.block, at.cell, static_cast<std::uint32_t>(offset)};
}

// ============================================================================
// EDITION
// ============================================================================

void Document::NormalizeParagraph(Paragraph& paragraph) const {
    if (paragraph.styles.GetLength() > paragraph.text.GetLength()) paragraph.styles.Truncate(paragraph.text.GetLength());
    while (paragraph.styles.GetLength() < paragraph.text.GetLength()) paragraph.styles.PushBack('\0');
    for (std::size_t index = 0; index < paragraph.styles.GetLength(); ++index) {
        if (static_cast<std::uint8_t>(paragraph.styles[index]) >= styles.GetSize()) paragraph.styles[index] = '\0';
    }
}

bool Document::InsertText(Position& at, StringView text, std::uint8_t style) {
    at = Clamp(at);
    if (text.Empty()) return false;
    if (ParagraphAt(at) == nullptr) {
        // Sur un objet : le texte va dans un nouveau paragraphe qui le suit.
        if (blocks.GetSize() >= MAX_BLOCKS) return false;
        InsertBlock(blocks, at.block + 1, ParagraphBlock());
        at = Position{at.block + 1, 0, 0};
    }
    if (style >= styles.GetSize()) style = 0;
    const bool in_cell = blocks[at.block].kind == BlockKind::Table;
    bool changed = false;
    String segment;
    const auto flush = [&]() {
        if (segment.IsEmpty()) return;
        Paragraph* paragraph = ParagraphAt(at);
        if (paragraph == nullptr) return;
        const std::size_t room = MAX_PARAGRAPH > paragraph->Size() ? MAX_PARAGRAPH - paragraph->Size() : 0;
        std::size_t length = segment.GetLength() < room ? segment.GetLength() : room;
        while (length > 0 && length < segment.GetLength() && IsContinuation(segment[length])) --length;
        if (length > 0) {
            paragraph->text.Insert(at.offset, segment.View().Sub(0, length));
            String marks;
            marks.Reserve(length);
            for (std::size_t index = 0; index < length; ++index) marks.PushBack(static_cast<char>(style));
            paragraph->styles.Insert(at.offset, marks.View());
            at.offset += static_cast<std::uint32_t>(length);
            changed = true;
        }
        segment.Clear();
    };
    for (std::size_t index = 0; index < text.Size(); ++index) {
        const char character = text[index];
        if (character == '\r') continue;
        if (character == '\n') {
            if (in_cell) {
                segment.PushBack(' ');
                continue;
            }
            flush();
            if (!Split(at)) break;
            changed = true;
            continue;
        }
        if (character == '\t') {
            segment.Append("    ");
            continue;
        }
        if (static_cast<unsigned char>(character) < 0x20 || character == 0x7F) continue;
        segment.PushBack(character);
    }
    flush();
    return changed;
}

bool Document::Split(Position& at) {
    at = Clamp(at);
    Block& block = blocks[at.block];
    if (blocks.GetSize() >= MAX_BLOCKS) return false;
    if (block.kind == BlockKind::Table) return false;
    if (block.kind != BlockKind::Paragraph) {
        InsertBlock(blocks, at.block + 1, ParagraphBlock());
        at = Position{at.block + 1, 0, 0};
        return true;
    }
    Paragraph& paragraph = block.paragraph;
    Block tail = ParagraphBlock(paragraph.kind);
    tail.paragraph.align = paragraph.align;
    tail.paragraph.list = paragraph.list;
    // Apres un titre, on revient au corps de texte.
    if (at.offset >= paragraph.Size() && paragraph.kind != ParagraphKind::Normal &&
        paragraph.kind != ParagraphKind::Code && paragraph.kind != ParagraphKind::Quote) {
        tail.paragraph.kind = ParagraphKind::Normal;
        tail.paragraph.align = Align::Left;
    }
    tail.paragraph.text = String{paragraph.text.View().Sub(at.offset, paragraph.Size() - at.offset)};
    const std::size_t styled = paragraph.styles.GetLength() > at.offset ? paragraph.styles.GetLength() - at.offset : 0;
    tail.paragraph.styles = String{paragraph.styles.View().Sub(at.offset, styled)};
    NormalizeParagraph(tail.paragraph);
    paragraph.text.Truncate(at.offset);
    if (paragraph.styles.GetLength() > at.offset) paragraph.styles.Truncate(at.offset);
    InsertBlock(blocks, at.block + 1, static_cast<Block&&>(tail));
    at = Position{at.block + 1, 0, 0};
    return true;
}

bool Document::Erase(Position& from, Position to) {
    from = Clamp(from);
    to = Clamp(to);
    if (Before(to, from)) {
        const Position swap = from;
        from = to;
        to = swap;
    }
    if (from == to) return false;

    const auto clear_cells = [](Table& table, std::size_t first, std::size_t first_offset, std::size_t last,
                                std::size_t last_offset) {
        for (std::size_t cell = first; cell <= last && cell < table.cells.GetSize(); ++cell) {
            Paragraph& paragraph = table.cells[cell];
            const std::size_t start = cell == first ? first_offset : 0;
            const std::size_t end = cell == last ? last_offset : paragraph.Size();
            EraseIn(paragraph, start, end);
        }
    };

    if (from.block == to.block) {
        Block& block = blocks[from.block];
        if (block.kind == BlockKind::Paragraph) {
            EraseIn(block.paragraph, from.offset, to.offset);
            return true;
        }
        if (block.kind == BlockKind::Table) {
            clear_cells(block.table, from.cell, from.offset, to.cell, to.offset);
            return true;
        }
        return false;
    }

    bool remove_first = false;
    {
        Block& first = blocks[from.block];
        if (first.kind == BlockKind::Paragraph) {
            EraseIn(first.paragraph, from.offset, first.paragraph.Size());
        } else if (first.kind == BlockKind::Table) {
            clear_cells(first.table, from.cell, from.offset, first.table.cells.GetSize() - 1,
                        first.table.cells.IsEmpty() ? 0 : first.table.cells[first.table.cells.GetSize() - 1].Size());
        } else {
            remove_first = true;
        }
    }
    {
        Block& last = blocks[to.block];
        if (last.kind == BlockKind::Paragraph) {
            EraseIn(last.paragraph, 0, to.offset);
        } else if (last.kind == BlockKind::Table) {
            clear_cells(last.table, 0, 0, to.cell, to.offset);
        }
    }
    RemoveBlocks(blocks, from.block + 1, to.block - from.block - 1);
    const std::size_t next = from.block + 1;
    if (blocks[from.block].kind == BlockKind::Paragraph && next < blocks.GetSize() &&
        blocks[next].kind == BlockKind::Paragraph) {
        Append(blocks[from.block].paragraph, blocks[next].paragraph);
        RemoveBlocks(blocks, next, 1);
    }
    if (remove_first) {
        RemoveBlocks(blocks, from.block, 1);
        if (blocks.IsEmpty()) blocks.PushBack(ParagraphBlock());
        from = Clamp(Position{from.block, 0, 0});
    }
    return true;
}

bool Document::Backspace(Position& at) {
    at = Clamp(at);
    Block& block = blocks[at.block];
    if (block.kind != BlockKind::Paragraph && block.kind != BlockKind::Table) {
        // Objet selectionne : on le retire.
        RemoveBlocks(blocks, at.block, 1);
        if (blocks.IsEmpty()) blocks.PushBack(ParagraphBlock());
        // Le curseur va a la fin du bloc precedent.
        at = at.block > 0 ? Clamp(Position{at.block - 1, 0xFFFFFFFFu, 0xFFFFFFFFu}) : Position{};
        return true;
    }
    Paragraph* paragraph = ParagraphAt(at);
    if (paragraph == nullptr) return false;
    if (at.offset > 0) {
        const std::size_t start = PreviousBoundary(paragraph->text.View(), at.offset);
        EraseIn(*paragraph, start, at.offset);
        at.offset = static_cast<std::uint32_t>(start);
        return true;
    }
    if (block.kind == BlockKind::Table) {
        if (at.cell > 0) at = Previous(at);
        return false;
    }
    // Debut de paragraphe : d'abord retirer la puce, puis fusionner.
    if (paragraph->list != ListKind::None) {
        paragraph->list = ListKind::None;
        return true;
    }
    if (at.block == 0) return false;
    Block& before = blocks[at.block - 1];
    if (before.kind == BlockKind::Paragraph) {
        const auto offset = static_cast<std::uint32_t>(before.paragraph.Size());
        Append(before.paragraph, *paragraph);
        RemoveBlocks(blocks, at.block, 1);
        at = Position{at.block - 1, 0, offset};
        return true;
    }
    if (before.kind == BlockKind::Table) {
        at = Previous(at);
        return false;
    }
    RemoveBlocks(blocks, at.block - 1, 1);
    at = Position{at.block - 1, 0, 0};
    return true;
}

bool Document::Delete(Position& at) {
    at = Clamp(at);
    Block& block = blocks[at.block];
    if (block.kind != BlockKind::Paragraph && block.kind != BlockKind::Table) {
        RemoveBlocks(blocks, at.block, 1);
        if (blocks.IsEmpty()) blocks.PushBack(ParagraphBlock());
        at = Clamp(Position{at.block, 0, 0});
        return true;
    }
    Paragraph* paragraph = ParagraphAt(at);
    if (paragraph == nullptr) return false;
    if (at.offset < paragraph->Size()) {
        EraseIn(*paragraph, at.offset, NextBoundary(paragraph->text.View(), at.offset));
        return true;
    }
    if (block.kind == BlockKind::Table || at.block + 1 >= blocks.GetSize()) return false;
    Block& after = blocks[at.block + 1];
    if (after.kind == BlockKind::Paragraph) {
        Append(*paragraph, after.paragraph);
        RemoveBlocks(blocks, at.block + 1, 1);
        return true;
    }
    if (after.kind == BlockKind::Table) return false;
    RemoveBlocks(blocks, at.block + 1, 1);
    return true;
}

std::uint8_t Document::StyleBefore(const Position& at) const {
    const Paragraph* paragraph = ParagraphAt(at);
    if (paragraph == nullptr || paragraph->Size() == 0) return 0;
    if (at.offset > 0) return paragraph->StyleAt(at.offset - 1);
    return paragraph->StyleAt(0);
}

bool Document::RangeHasFlag(const Position& from, const Position& to, std::uint8_t flag) const {
    if (!Before(from, to)) return (Style(StyleBefore(from)).flags & flag) != 0;
    bool all = true;
    bool any = false;
    for (std::uint32_t block = from.block; block <= to.block && block < blocks.GetSize() && all; ++block) {
        const Block& current = blocks[block];
        const auto check = [&](const Paragraph& paragraph, std::size_t start, std::size_t end) {
            for (std::size_t index = start; index < end && index < paragraph.Size(); ++index) {
                any = true;
                if ((Style(paragraph.StyleAt(index)).flags & flag) == 0) {
                    all = false;
                    return;
                }
            }
        };
        if (current.kind == BlockKind::Paragraph) {
            check(current.paragraph, block == from.block ? from.offset : 0,
                  block == to.block ? to.offset : current.paragraph.Size());
        } else if (current.kind == BlockKind::Table) {
            const std::size_t first = block == from.block ? from.cell : 0;
            const std::size_t last = block == to.block ? to.cell : current.table.cells.GetSize() - 1;
            for (std::size_t cell = first; cell <= last && cell < current.table.cells.GetSize() && all; ++cell) {
                const Paragraph& paragraph = current.table.cells[cell];
                check(paragraph, block == from.block && cell == from.cell ? from.offset : 0,
                      block == to.block && cell == to.cell ? to.offset : paragraph.Size());
            }
        }
    }
    return any && all;
}

bool Document::InsertBlockAt(Position& at, Block&& inserted) {
    at = Clamp(at);
    if (blocks.GetSize() + 2 > MAX_BLOCKS) return false;
    std::size_t index = at.block + 1u;
    const Block& block = blocks[at.block];
    if (block.kind == BlockKind::Paragraph) {
        if (at.offset == 0) {
            // Debut (ou paragraphe vide) : l'objet passe devant.
            index = at.block;
        } else if (at.offset < block.paragraph.Size()) {
            Position split = at;
            if (!Split(split)) return false;
            index = split.block;
        }
    }
    const bool table = inserted.kind == BlockKind::Table;
    InsertBlock(blocks, index, static_cast<Block&&>(inserted));
    // Toujours un paragraphe apres l'objet : le curseur doit pouvoir y aller.
    if (index + 1 >= blocks.GetSize() || blocks[index + 1].kind != BlockKind::Paragraph) {
        InsertBlock(blocks, index + 1, ParagraphBlock());
    }
    at = table ? Position{static_cast<std::uint32_t>(index), 0, 0} : Position{static_cast<std::uint32_t>(index + 1), 0, 0};
    return true;
}

bool Document::InsertTable(Position& at, std::uint16_t rows, std::uint16_t columns) {
    if (rows == 0 || columns == 0) return false;
    if (rows > MAX_TABLE_ROWS) rows = MAX_TABLE_ROWS;
    if (columns > MAX_TABLE_COLUMNS) columns = MAX_TABLE_COLUMNS;
    if (blocks[Clamp(at).block].kind == BlockKind::Table) return false;
    Block block;
    block.kind = BlockKind::Table;
    block.table.rows = rows;
    block.table.columns = columns;
    block.table.cells.Reserve(static_cast<std::size_t>(rows) * columns);
    for (std::size_t cell = 0; cell < static_cast<std::size_t>(rows) * columns; ++cell) block.table.cells.PushBack(Paragraph{});
    return InsertBlockAt(at, static_cast<Block&&>(block));
}

bool Document::InsertPicture(Position& at, std::uint32_t picture, Cp width, Cp height) {
    if (FindPicture(picture) == nullptr) return false;
    Block block;
    block.kind = BlockKind::Image;
    block.picture = picture;
    block.width = width;
    block.height = height;
    return InsertBlockAt(at, static_cast<Block&&>(block));
}

bool Document::InsertPageBreak(Position& at) {
    Block block;
    block.kind = BlockKind::PageBreak;
    return InsertBlockAt(at, static_cast<Block&&>(block));
}

bool Document::InsertContents(Position& at) {
    Block block;
    block.kind = BlockKind::Contents;
    return InsertBlockAt(at, static_cast<Block&&>(block));
}

bool Document::AddRow(Position& at, bool below) {
    at = Clamp(at);
    Block& block = blocks[at.block];
    if (block.kind != BlockKind::Table || block.table.rows >= MAX_TABLE_ROWS) return false;
    Table& table = block.table;
    const std::size_t row = at.cell / table.columns;
    const std::size_t column = at.cell % table.columns;
    const std::size_t inserted = below ? row + 1 : row;
    Vector<Paragraph> cells;
    cells.Reserve(table.cells.GetSize() + table.columns);
    for (std::size_t current = 0; current <= table.rows; ++current) {
        if (current == inserted) {
            for (std::size_t cell = 0; cell < table.columns; ++cell) cells.PushBack(Paragraph{});
        }
        if (current == table.rows) break;
        for (std::size_t cell = 0; cell < table.columns; ++cell) {
            cells.PushBack(static_cast<Paragraph&&>(table.cells[current * table.columns + cell]));
        }
    }
    table.cells = static_cast<Vector<Paragraph>&&>(cells);
    ++table.rows;
    at = Position{at.block, static_cast<std::uint32_t>(inserted * table.columns + column), 0};
    return true;
}

bool Document::AddColumn(Position& at, bool right) {
    at = Clamp(at);
    Block& block = blocks[at.block];
    if (block.kind != BlockKind::Table || block.table.columns >= MAX_TABLE_COLUMNS) return false;
    Table& table = block.table;
    const std::size_t row = at.cell / table.columns;
    const std::size_t column = at.cell % table.columns;
    const std::size_t inserted = right ? column + 1 : column;
    Vector<Paragraph> cells;
    cells.Reserve(table.cells.GetSize() + table.rows);
    for (std::size_t current = 0; current < table.rows; ++current) {
        for (std::size_t cell = 0; cell <= table.columns; ++cell) {
            if (cell == inserted) cells.PushBack(Paragraph{});
            if (cell < table.columns) cells.PushBack(static_cast<Paragraph&&>(table.cells[current * table.columns + cell]));
        }
    }
    table.cells = static_cast<Vector<Paragraph>&&>(cells);
    ++table.columns;
    at = Position{at.block, static_cast<std::uint32_t>(row * table.columns + inserted), 0};
    return true;
}

bool Document::RemoveRow(Position& at) {
    at = Clamp(at);
    Block& block = blocks[at.block];
    if (block.kind != BlockKind::Table) return false;
    Table& table = block.table;
    if (table.rows <= 1) {
        RemoveBlocks(blocks, at.block, 1);
        if (blocks.IsEmpty()) blocks.PushBack(ParagraphBlock());
        at = Clamp(Position{at.block, 0, 0});
        return true;
    }
    const std::size_t row = at.cell / table.columns;
    const std::size_t column = at.cell % table.columns;
    Vector<Paragraph> cells;
    cells.Reserve(table.cells.GetSize());
    for (std::size_t index = 0; index < table.cells.GetSize(); ++index) {
        if (index / table.columns != row) cells.PushBack(static_cast<Paragraph&&>(table.cells[index]));
    }
    table.cells = static_cast<Vector<Paragraph>&&>(cells);
    --table.rows;
    const std::size_t kept = row < table.rows ? row : table.rows - 1u;
    at = Position{at.block, static_cast<std::uint32_t>(kept * table.columns + column), 0};
    return true;
}

bool Document::RemoveColumn(Position& at) {
    at = Clamp(at);
    Block& block = blocks[at.block];
    if (block.kind != BlockKind::Table) return false;
    Table& table = block.table;
    if (table.columns <= 1) {
        RemoveBlocks(blocks, at.block, 1);
        if (blocks.IsEmpty()) blocks.PushBack(ParagraphBlock());
        at = Clamp(Position{at.block, 0, 0});
        return true;
    }
    const std::size_t row = at.cell / table.columns;
    const std::size_t column = at.cell % table.columns;
    Vector<Paragraph> cells;
    cells.Reserve(table.cells.GetSize());
    for (std::size_t index = 0; index < table.cells.GetSize(); ++index) {
        if (index % table.columns != column) cells.PushBack(static_cast<Paragraph&&>(table.cells[index]));
    }
    table.cells = static_cast<Vector<Paragraph>&&>(cells);
    --table.columns;
    const std::size_t kept = column < table.columns ? column : table.columns - 1u;
    at = Position{at.block, static_cast<std::uint32_t>(row * table.columns + kept), 0};
    return true;
}

void Document::PlainText(const Position& from, const Position& to, String& out) const {
    constexpr std::size_t LIMIT = 1024 * 1024;
    const Position first = Clamp(Before(to, from) ? to : from);
    const Position last = Clamp(Before(to, from) ? from : to);
    const auto append = [&](StringView text) {
        if (out.GetLength() + text.Size() <= LIMIT) out.Append(text);
    };
    for (std::uint32_t block = first.block; block <= last.block && block < blocks.GetSize(); ++block) {
        const Block& current = blocks[block];
        if (block != first.block) append(StringView{"\n"});
        if (current.kind == BlockKind::Paragraph) {
            const std::size_t start = block == first.block ? first.offset : 0;
            const std::size_t end = block == last.block ? last.offset : current.paragraph.Size();
            if (end > start) append(current.paragraph.text.View().Sub(start, end - start));
        } else if (current.kind == BlockKind::Table) {
            const std::size_t first_cell = block == first.block ? first.cell : 0;
            const std::size_t last_cell = block == last.block ? last.cell : current.table.cells.GetSize() - 1;
            for (std::size_t cell = first_cell; cell <= last_cell && cell < current.table.cells.GetSize(); ++cell) {
                if (cell != first_cell) append(StringView{cell % current.table.columns == 0 ? "\n" : "\t"});
                const Paragraph& paragraph = current.table.cells[cell];
                const std::size_t start = block == first.block && cell == first.cell ? first.offset : 0;
                const std::size_t end = block == last.block && cell == last.cell ? last.offset : paragraph.Size();
                if (end > start) append(paragraph.text.View().Sub(start, end - start));
            }
        }
    }
}

} /* namespace aura::doc */
