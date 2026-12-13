#include "doc/layout.hpp"

namespace aura::doc {

namespace {

    constexpr Cp LINE_SPACING = 115;  // pour cent de la taille
    constexpr Cp LIST_INDENT = 18 * POINT;
    constexpr Cp CELL_PADDING_X = 4 * POINT;
    constexpr Cp CELL_PADDING_Y = 3 * POINT;
    constexpr Cp OBJECT_SPACING = 6 * POINT;
    constexpr Cp MIN_COLUMN = 36 * POINT;
    constexpr std::uint32_t BORDER = 0x7F7F7FFFu;
    constexpr std::uint32_t HEADER_FILL = 0xD9E2F3FFu;
    constexpr std::uint32_t QUOTE_BAR = 0xBFBFBFFFu;

    struct Resolved {
        FontId font = 0;
        Cp size = 11 * POINT;
        std::uint32_t color = 0x000000FFu;
        std::uint32_t highlight = 0;
        std::uint8_t decorations = 0;
    };

    /// Styles resolus d'un paragraphe, avec un cache du dernier indice : le
    /// style change rarement d'un caractere au suivant.
    class StyleCache {
    public:
        StyleCache(const Document& document, const Paragraph& paragraph, std::uint8_t extra_flags)
            : m_document(document), m_paragraph(paragraph), m_extra(extra_flags) {}

        const Resolved& At(std::size_t offset) { return Get(m_paragraph.StyleAt(offset)); }

        const Resolved& Get(std::uint8_t index) {
            if (index == m_index && m_valid) return m_resolved;
            FontFamily family = FontFamily::Sans;
            std::uint8_t flags = 0;
            m_document.Resolve(m_paragraph, index, family, m_resolved.size, flags, m_resolved.color, m_resolved.highlight);
            flags = static_cast<std::uint8_t>(flags | m_extra);
            m_resolved.font = FontFor(family, (flags & style::BOLD) != 0, (flags & style::ITALIC) != 0);
            m_resolved.decorations = static_cast<std::uint8_t>(flags & (style::UNDERLINE | style::STRIKE));
            m_index = index;
            m_valid = true;
            return m_resolved;
        }

    private:
        const Document& m_document;
        const Paragraph& m_paragraph;
        std::uint8_t m_extra;
        std::uint8_t m_index = 0;
        bool m_valid = false;
        Resolved m_resolved{};
    };

    struct LineInfo {
        std::uint32_t start = 0;
        std::uint32_t content_end = 0;
        std::uint32_t end = 0;
        Cp width = 0;
        Cp ascent = 0;
        Cp descent = 0;
        Cp height = 0;
        std::uint32_t spaces = 0;
        bool last = false;
    };

    [[nodiscard]] Cp Percent(Cp value, Cp percent) {
        return static_cast<Cp>(static_cast<std::int64_t>(value) * percent / 100);
    }

    void AppendNumber(String& out, std::uint32_t value) {
        char digits[12];
        std::size_t count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0 && count < sizeof(digits));
        while (count > 0) out.PushBack(digits[--count]);
    }

    class Builder {
    public:
        Builder(const Document& document, Layout& layout, Cp width, Cp height, const Vector<LaidHeading>* previous)
            : m_document(document), m_layout(layout), m_previous(previous) {
            const PageSetup& page = document.page;
            m_left = page.margin_left;
            m_right = width - page.margin_right;
            m_top = page.margin_top;
            m_bottom = height - page.margin_bottom;
            // Marges absurdes : on garde une colonne et une hauteur utilisables.
            if (m_right - m_left < 2 * MIN_COLUMN) {
                m_left = width / 10;
                m_right = width - width / 10;
            }
            if (m_bottom - m_top < 2 * MIN_COLUMN) {
                m_top = height / 10;
                m_bottom = height - height / 10;
            }
        }

        void Run() {
            NewPage();
            std::uint32_t numbering = 0;
            for (std::size_t index = 0; index < m_document.blocks.GetSize(); ++index) {
                const Block& block = m_document.blocks[index];
                const auto id = static_cast<std::uint32_t>(index);
                if (block.kind == BlockKind::Paragraph && block.paragraph.list == ListKind::Numbered) {
                    ++numbering;
                } else {
                    numbering = 0;
                }
                switch (block.kind) {
                case BlockKind::Paragraph: LayoutParagraph(block.paragraph, Position{id, 0, 0}, numbering); break;
                case BlockKind::Table: LayoutTable(block.table, id); break;
                case BlockKind::Image: LayoutImage(block, id); break;
                case BlockKind::PageBreak: LayoutBreak(id); break;
                case BlockKind::Contents: LayoutContents(block, id); break;
                }
            }
        }

    private:
        LaidPage& Page() { return m_layout.pages[m_layout.pages.GetSize() - 1]; }
        [[nodiscard]] std::uint32_t PageIndex() const { return static_cast<std::uint32_t>(m_layout.pages.GetSize() - 1); }

        void NewPage() {
            if (m_layout.pages.GetSize() < MAX_PAGES) m_layout.pages.PushBack(LaidPage{});
            m_y = m_top;
        }

        /// Fait de la place pour `height` : nouvelle page si la courante deborde
        /// et contient deja quelque chose.
        void Reserve(Cp height) {
            if (m_y + height > m_bottom && m_y > m_top) NewPage();
        }

        // --- Lignes ---

        void BreakLines(const Paragraph& paragraph, StyleCache& styles, Cp width, Vector<LineInfo>& lines) {
            lines.Clear();
            const StringView text = paragraph.text.View();
            const std::size_t size = text.Size();
            std::size_t start = 0;
            do {
                std::size_t content_end = size;
                const std::size_t end = FindBreak(text, styles, start, width, content_end);
                lines.PushBack(Measure(text, styles, start, content_end, end));
                start = end;
            } while (start < size);
            lines[lines.GetSize() - 1].last = true;
        }

        std::size_t FindBreak(StringView text, StyleCache& styles, std::size_t start, Cp width, std::size_t& content_end) {
            Cp x = 0;
            std::size_t break_end = 0;
            std::size_t space_start = start;
            std::size_t index = start;
            while (index < text.Size()) {
                const std::size_t at = index;
                const std::uint32_t codepoint = DecodeUtf8(text, index);
                const Resolved& style = styles.At(at);
                const Cp advance = CharWidth(style.font, codepoint, style.size);
                if (codepoint == ' ') {
                    if (at == start || text[at - 1] != ' ') space_start = at;
                    break_end = index;
                    x += advance;
                    continue;
                }
                if (x + advance > width && at > start) {
                    if (break_end > start) {
                        content_end = space_start;
                        return break_end;
                    }
                    content_end = at;
                    return at;
                }
                x += advance;
            }
            content_end = text.Size();
            return text.Size();
        }

        LineInfo Measure(StringView text, StyleCache& styles, std::size_t start, std::size_t content_end, std::size_t end) {
            LineInfo line;
            line.start = static_cast<std::uint32_t>(start);
            line.content_end = static_cast<std::uint32_t>(content_end);
            line.end = static_cast<std::uint32_t>(end);
            Cp largest = 0;
            for (std::size_t index = start; index < end;) {
                const std::size_t at = index;
                const std::uint32_t codepoint = DecodeUtf8(text, index);
                const Resolved& style = styles.At(at);
                if (at < content_end) {
                    line.width += CharWidth(style.font, codepoint, style.size);
                    if (codepoint == ' ') ++line.spaces;
                }
                const Cp ascent = Ascent(style.font, style.size);
                const Cp descent = Descent(style.font, style.size);
                if (ascent > line.ascent) line.ascent = ascent;
                if (descent > line.descent) line.descent = descent;
                if (style.size > largest) largest = style.size;
            }
            if (largest == 0) {
                // Ligne vide : la taille du style courant.
                const Resolved& style = styles.At(start > 0 ? start - 1 : 0);
                line.ascent = Ascent(style.font, style.size);
                line.descent = Descent(style.font, style.size);
                largest = style.size;
            }
            line.height = Percent(largest, LINE_SPACING);
            if (line.height < line.ascent + line.descent) line.height = line.ascent + line.descent;
            return line;
        }

        /// Place une ligne a `top` : segments, decorations, ligne d'edition.
        void PlaceLine(const Paragraph& paragraph, StyleCache& styles, const LineInfo& info, const Position& at,
                       Cp left, Cp right, Cp top, Align align) {
            LaidPage& page = Page();
            const StringView text = paragraph.text.View();
            const Cp available = right - left;
            Cp offset = 0;
            Cp word_spacing = 0;
            if (align == Align::Center) offset = (available - info.width) / 2;
            if (align == Align::Right) offset = available - info.width;
            if (align == Align::Justify && !info.last && info.spaces > 0 && available > info.width) {
                word_spacing = (available - info.width) / static_cast<Cp>(info.spaces);
            }
            if (offset < 0) offset = 0;
            const Cp baseline = top + (info.height - info.ascent - info.descent) / 2 + info.ascent;

            LaidLine line;
            line.start = Position{at.block, at.cell, info.start};
            line.end = info.end;
            line.content_end = info.content_end;
            line.x = left + offset;
            line.top = top;
            line.height = info.height;
            line.baseline = baseline;
            line.left = left;
            line.right = right;
            line.first_run = static_cast<std::uint32_t>(page.runs.GetSize());
            line.last = info.last;
            const auto line_index = static_cast<std::uint32_t>(page.lines.GetSize());

            Cp x = line.x;
            std::size_t index = info.start;
            while (index < info.end) {
                const std::uint8_t style_index = paragraph.StyleAt(index);
                const Resolved style = styles.Get(style_index);
                const std::size_t run_start = index;
                Cp width = 0;
                while (index < info.end && paragraph.StyleAt(index) == style_index) {
                    const std::uint32_t codepoint = DecodeUtf8(text, index);
                    width += CharWidth(style.font, codepoint, style.size);
                    if (codepoint == ' ') width += word_spacing;
                }
                LaidRun run;
                run.x = x;
                run.baseline = baseline;
                run.width = width;
                run.start = static_cast<std::uint32_t>(run_start);
                run.end = static_cast<std::uint32_t>(index);
                run.line = line_index;
                run.font = style.font;
                run.size = style.size;
                run.color = style.color;
                run.highlight = style.highlight;
                run.decorations = style.decorations;
                run.word_spacing = word_spacing;
                Decorate(run);
                page.runs.PushBack(run);
                x += width;
            }
            line.run_count = static_cast<std::uint32_t>(page.runs.GetSize()) - line.first_run;
            page.lines.PushBack(line);
        }

        /// Surlignage, soulignement et barre : des rectangles sous le texte.
        void Decorate(const LaidRun& run) {
            LaidPage& page = Page();
            if (run.highlight != 0) {
                const Cp ascent = Ascent(run.font, run.size);
                page.boxes.PushBack(LaidBox{run.x, run.baseline - ascent, run.width, ascent + Descent(run.font, run.size),
                                            run.highlight, 0, 0});
            }
            Cp thickness = Percent(run.size, 5);
            if (thickness < 50) thickness = 50;
            if ((run.decorations & style::UNDERLINE) != 0) {
                page.boxes.PushBack(LaidBox{run.x, run.baseline + Percent(run.size, 10), run.width, thickness, run.color, 0, 0});
            }
            if ((run.decorations & style::STRIKE) != 0) {
                page.boxes.PushBack(LaidBox{run.x, run.baseline - Percent(run.size, 28), run.width, thickness, run.color, 0, 0});
            }
        }

        void Generated(StringView text, Cp x, Cp baseline, FontId font, Cp size, std::uint32_t color) {
            LaidPage& page = Page();
            LaidRun run;
            run.x = x;
            run.baseline = baseline;
            run.start = static_cast<std::uint32_t>(page.extra.GetLength());
            page.extra.Append(text);
            run.end = static_cast<std::uint32_t>(page.extra.GetLength());
            run.width = TextWidth(font, text, size);
            run.font = font;
            run.size = size;
            run.color = color;
            page.runs.PushBack(run);
        }

        void ObjectLine(std::uint32_t block, Cp x, Cp top, Cp height, Cp left, Cp right) {
            LaidLine line;
            line.start = Position{block, 0, 0};
            line.x = x;
            line.top = top;
            line.height = height;
            line.baseline = top + height;
            line.left = left;
            line.right = right;
            line.object = true;
            line.first_run = static_cast<std::uint32_t>(Page().runs.GetSize());
            Page().lines.PushBack(line);
        }

        // --- Blocs ---

        void LayoutParagraph(const Paragraph& paragraph, const Position& at, std::uint32_t number) {
            const ParagraphLook look = LookOf(paragraph.kind);
            const Cp indent = look.indent + (paragraph.list != ListKind::None ? LIST_INDENT : 0);
            const Cp left = m_left + indent;
            const Cp right = m_right;
            if (m_y > m_top) m_y += look.space_before;
            StyleCache styles(m_document, paragraph, 0);
            BreakLines(paragraph, styles, right - left, m_lines);
            const std::uint8_t level = OutlineLevel(paragraph.kind);
            for (std::size_t index = 0; index < m_lines.GetSize(); ++index) {
                const LineInfo& info = m_lines[index];
                Reserve(info.height);
                if (look.background != 0) {
                    Page().boxes.PushBack(LaidBox{left - 4 * POINT, m_y, right - left + 8 * POINT, info.height, look.background, 0, 0});
                }
                if (look.bar) Page().boxes.PushBack(LaidBox{left - 12 * POINT, m_y, 250, info.height, QUOTE_BAR, 0, 0});
                PlaceLine(paragraph, styles, info, at, left, right, m_y, paragraph.align);
                if (index == 0) {
                    const LaidLine& line = Page().lines[Page().lines.GetSize() - 1];
                    if (paragraph.list != ListKind::None) {
                        const Resolved& style = styles.Get(0);
                        String marker;
                        if (paragraph.list == ListKind::Bullet) {
                            marker.Append("\xE2\x80\xA2");  // puce U+2022
                        } else {
                            AppendNumber(marker, number == 0 ? 1 : number);
                            marker.PushBack('.');
                        }
                        Generated(marker.View(), left - LIST_INDENT + 4 * POINT, line.baseline,
                                  FontFor(FontFamilyOf(style.font), false, false), style.size, style.color);
                    }
                    if (level != 0) RecordHeading(at.block, level, paragraph.text.View());
                }
                m_y += info.height;
            }
            m_y += look.space_after;
        }

        void RecordHeading(std::uint32_t block, std::uint8_t level, StringView text) {
            if (m_layout.headings.GetSize() >= 1000) return;
            LaidHeading heading;
            heading.block = block;
            heading.level = level;
            heading.page = PageIndex();
            heading.y = m_y;
            heading.text = String{text.Sub(0, text.Size() < 200 ? text.Size() : 200)};
            m_layout.headings.PushBack(static_cast<LaidHeading&&>(heading));
        }

        void LayoutTable(const Table& table, std::uint32_t block) {
            if (table.columns == 0 || table.rows == 0 || table.cells.GetSize() < table.CellCount()) return;
            if (m_y > m_top) m_y += 4 * POINT;
            const Cp column = (m_right - m_left) / table.columns;
            const Cp inner = column - 2 * CELL_PADDING_X;
            for (std::uint16_t row = 0; row < table.rows; ++row) {
                const std::uint8_t extra = table.header && row == 0 ? style::BOLD : 0;
                // Hauteur de la ligne : la plus haute de ses cellules.
                Cp row_height = 0;
                for (std::uint16_t cell = 0; cell < table.columns; ++cell) {
                    const Paragraph& paragraph = table.cells[static_cast<std::size_t>(row) * table.columns + cell];
                    StyleCache styles(m_document, paragraph, extra);
                    BreakLines(paragraph, styles, inner, m_lines);
                    Cp height = 0;
                    for (const LineInfo& line : m_lines) height += line.height;
                    if (height > row_height) row_height = height;
                }
                row_height += 2 * CELL_PADDING_Y;
                Reserve(row_height);
                for (std::uint16_t cell = 0; cell < table.columns; ++cell) {
                    const std::size_t index = static_cast<std::size_t>(row) * table.columns + cell;
                    const Paragraph& paragraph = table.cells[index];
                    const Cp x = m_left + cell * column;
                    Page().boxes.PushBack(LaidBox{x, m_y, column, row_height, extra != 0 ? HEADER_FILL : 0u, BORDER, 75});
                    StyleCache styles(m_document, paragraph, extra);
                    BreakLines(paragraph, styles, inner, m_lines);
                    Cp y = m_y + CELL_PADDING_Y;
                    for (const LineInfo& line : m_lines) {
                        PlaceLine(paragraph, styles, line, Position{block, static_cast<std::uint32_t>(index), 0},
                                  x + CELL_PADDING_X, x + column - CELL_PADDING_X, y, paragraph.align);
                        y += line.height;
                    }
                }
                m_y += row_height;
            }
            m_y += 8 * POINT;
        }

        void LayoutImage(const Block& block, std::uint32_t id) {
            const Picture* picture = m_document.FindPicture(block.picture);
            Cp width = block.width;
            Cp height = block.height;
            if (picture != nullptr) {
                // 96 points par pouce a l'ecran : un pixel vaut 0,75 pt.
                const Cp natural_width = static_cast<Cp>(picture->Width()) * 75;
                const Cp natural_height = static_cast<Cp>(picture->Height()) * 75;
                if (width <= 0 && height <= 0) {
                    width = natural_width;
                    height = natural_height;
                } else if (height <= 0) {
                    height = static_cast<Cp>(static_cast<std::int64_t>(natural_height) * width / natural_width);
                } else if (width <= 0) {
                    width = static_cast<Cp>(static_cast<std::int64_t>(natural_width) * height / natural_height);
                }
            }
            if (width <= 0) width = 72 * POINT;
            if (height <= 0) height = 72 * POINT;
            const Cp available = m_right - m_left;
            if (width > available) {
                height = static_cast<Cp>(static_cast<std::int64_t>(height) * available / width);
                width = available;
            }
            const Cp tallest = m_bottom - m_top;
            if (height > tallest) {
                width = static_cast<Cp>(static_cast<std::int64_t>(width) * tallest / height);
                height = tallest;
            }
            if (m_y > m_top) m_y += 4 * POINT;
            Reserve(height);
            Cp x = m_left;
            if (block.align == Align::Center) x = m_left + (available - width) / 2;
            if (block.align == Align::Right) x = m_right - width;
            if (picture != nullptr) {
                Page().images.PushBack(LaidImage{x, m_y, width, height, block.picture, id});
            } else {
                Page().boxes.PushBack(LaidBox{x, m_y, width, height, 0xEEEEEEFFu, BORDER, 100});
            }
            ObjectLine(id, x, m_y, height, m_left, m_right);
            m_y += height + OBJECT_SPACING;
        }

        void LayoutBreak(std::uint32_t id) {
            ObjectLine(id, m_left, m_y, 12 * POINT, m_left, m_right);
            NewPage();
        }

        void LayoutContents(const Block& block, std::uint32_t id) {
            const std::uint32_t ink = 0x1F3864FFu;
            const Cp title_size = 16 * POINT;
            const Cp title_height = Percent(title_size, 150);
            if (m_y > m_top) m_y += 6 * POINT;
            Reserve(title_height);
            ObjectLine(id, m_left, m_y, title_height, m_left, m_right);
            Generated(StringView{"Table des mati\xC3\xA8res"}, m_left, m_y + Ascent(1, title_size), FontFor(FontFamily::Sans, true, false),
                      title_size, ink);
            m_y += title_height + 4 * POINT;

            const Cp size = 11 * POINT;
            const Cp height = Percent(size, 150);
            const Cp dot = CharWidth(0, '.', size);
            for (std::size_t index = 0; index < m_headings.GetSize(); ++index) {
                const LaidHeading& heading = m_headings[index];
                if (heading.level > block.depth) continue;
                std::uint32_t page_number = 1;
                if (m_previous != nullptr) {
                    for (const LaidHeading& known : *m_previous) {
                        if (known.block == heading.block) page_number = known.page + 1;
                    }
                }
                Reserve(height);
                const FontId font = FontFor(FontFamily::Sans, heading.level == 1, false);
                const Cp indent = static_cast<Cp>(heading.level - 1) * 14 * POINT;
                String number;
                AppendNumber(number, page_number);
                const Cp number_width = TextWidth(font, number.View(), size);
                const Cp room = m_right - m_left - indent - number_width - 18 * POINT;
                // Titre tronque a la place disponible.
                String title;
                const StringView text = heading.text.View();
                Cp used = 0;
                const Cp ellipsis = CharWidth(font, 0x2026, size);
                for (std::size_t at = 0; at < text.Size();) {
                    const std::size_t from = at;
                    const std::uint32_t codepoint = DecodeUtf8(text, at);
                    const Cp advance = CharWidth(font, codepoint, size);
                    if (used + advance + ellipsis > room) {
                        title.Append("\xE2\x80\xA6");
                        used += ellipsis;
                        break;
                    }
                    title.Append(text.Sub(from, at - from));
                    used += advance;
                }
                const Cp baseline = m_y + (height - Ascent(font, size) - Descent(font, size)) / 2 + Ascent(font, size);
                ObjectLine(id, m_left, m_y, height, m_left, m_right);
                Generated(title.View(), m_left + indent, baseline, font, size, 0x000000FFu);
                // Points de conduite jusqu'au numero.
                const Cp leader_start = m_left + indent + used + 4 * POINT;
                const Cp leader_end = m_right - number_width - 4 * POINT;
                if (dot > 0 && leader_end > leader_start) {
                    String dots;
                    const Cp count = (leader_end - leader_start) / dot;
                    for (Cp step = 0; step < count && step < 400; ++step) dots.PushBack('.');
                    Generated(dots.View(), leader_end - count * dot, baseline, 0, size, 0x7F7F7FFFu);
                }
                Generated(number.View(), m_right - number_width, baseline, font, size, 0x000000FFu);
                m_y += height;
            }
            m_y += 8 * POINT;
        }

    public:
        Vector<LaidHeading> m_headings{};  ///< titres connus d'avance (sommaire)

    private:
        const Document& m_document;
        Layout& m_layout;
        const Vector<LaidHeading>* m_previous;
        Vector<LineInfo> m_lines{};
        Cp m_left = 0;
        Cp m_right = 0;
        Cp m_top = 0;
        Cp m_bottom = 0;
        Cp m_y = 0;
    };

    void CollectHeadings(const Document& document, Vector<LaidHeading>& out) {
        out.Clear();
        for (std::size_t index = 0; index < document.blocks.GetSize() && out.GetSize() < 1000; ++index) {
            const Block& block = document.blocks[index];
            if (block.kind != BlockKind::Paragraph) continue;
            const std::uint8_t level = OutlineLevel(block.paragraph.kind);
            if (level == 0) continue;
            LaidHeading heading;
            heading.block = static_cast<std::uint32_t>(index);
            heading.level = level;
            const StringView text = block.paragraph.text.View();
            heading.text = String{text.Sub(0, text.Size() < 200 ? text.Size() : 200)};
            out.PushBack(static_cast<LaidHeading&&>(heading));
        }
    }

    [[nodiscard]] std::uint32_t CountSpaces(StringView text) {
        std::uint32_t spaces = 0;
        for (std::size_t index = 0; index < text.Size(); ++index) {
            if (text[index] == ' ') ++spaces;
        }
        return spaces;
    }

} /* namespace */

void Layout::Build(const Document& document) {
    m_width = doc::PageWidth(document.page);
    m_height = doc::PageHeight(document.page);
    bool contents = false;
    for (const Block& block : document.blocks) contents = contents || block.kind == BlockKind::Contents;

    pages.Clear();
    headings.Clear();
    {
        Builder builder(document, *this, m_width, m_height, nullptr);
        CollectHeadings(document, builder.m_headings);
        builder.Run();
    }
    if (!contents) return;
    // Seconde passe : le sommaire connait maintenant les pages des titres.
    Vector<LaidHeading> known = static_cast<Vector<LaidHeading>&&>(headings);
    pages.Clear();
    headings.Clear();
    Builder builder(document, *this, m_width, m_height, &known);
    CollectHeadings(document, builder.m_headings);
    builder.Run();
}

StringView Layout::RunText(const Document& document, std::uint32_t page, const LaidRun& run) const {
    if (page >= pages.GetSize()) return StringView{};
    const LaidPage& laid = pages[page];
    if (run.line == NO_LINE) {
        if (run.end > laid.extra.GetLength() || run.start > run.end) return StringView{};
        return laid.extra.View().Sub(run.start, run.end - run.start);
    }
    if (run.line >= laid.lines.GetSize()) return StringView{};
    const Paragraph* paragraph = document.ParagraphAt(laid.lines[run.line].start);
    if (paragraph == nullptr || run.end > paragraph->Size() || run.start > run.end) return StringView{};
    return paragraph->text.View().Sub(run.start, run.end - run.start);
}

bool Layout::Find(const Position& position, std::uint32_t& page, std::uint32_t& line) const {
    bool found = false;
    for (std::size_t page_index = 0; page_index < pages.GetSize(); ++page_index) {
        const LaidPage& laid = pages[page_index];
        for (std::size_t line_index = 0; line_index < laid.lines.GetSize(); ++line_index) {
            const LaidLine& current = laid.lines[line_index];
            if (current.start.block != position.block || current.start.cell != position.cell) continue;
            if (current.object) {
                page = static_cast<std::uint32_t>(page_index);
                line = static_cast<std::uint32_t>(line_index);
                return true;
            }
            if (position.offset < current.start.offset) continue;
            page = static_cast<std::uint32_t>(page_index);
            line = static_cast<std::uint32_t>(line_index);
            found = true;
            if (position.offset < current.end || current.last) return true;
        }
    }
    return found;
}

Cp Layout::OffsetX(const Document& document, std::uint32_t page, std::uint32_t line, std::uint32_t offset) const {
    const LaidPage& laid = pages[page];
    const LaidLine& current = laid.lines[line];
    Cp x = current.x;
    for (std::uint32_t index = 0; index < current.run_count; ++index) {
        const LaidRun& run = laid.runs[current.first_run + index];
        if (run.line != line) continue;
        if (offset <= run.start) return run.x;
        const StringView text = RunText(document, page, run);
        if (offset <= run.end) {
            const StringView part = text.Sub(0, offset - run.start);
            return run.x + TextWidth(run.font, part, run.size) + static_cast<Cp>(CountSpaces(part)) * run.word_spacing;
        }
        x = run.x + run.width;
    }
    return x;
}

bool Layout::Caret(const Document& document, const Position& position, std::uint32_t& page, Cp& x, Cp& top,
                   Cp& height) const {
    std::uint32_t line = 0;
    if (!Find(position, page, line)) return false;
    const LaidLine& current = pages[page].lines[line];
    x = current.object ? current.x : OffsetX(document, page, line, position.offset);
    top = current.top;
    height = current.height;
    return true;
}

Position Layout::InLine(const Document& document, std::uint32_t page, std::uint32_t line, Cp x) const {
    const LaidPage& laid = pages[page];
    const LaidLine& current = laid.lines[line];
    if (current.object) return current.start;
    const std::uint32_t limit = current.last ? current.end : current.content_end;
    Position best = current.start;
    Cp best_distance = x > current.x ? x - current.x : current.x - x;
    for (std::uint32_t index = 0; index < current.run_count; ++index) {
        const LaidRun& run = laid.runs[current.first_run + index];
        if (run.line != line) continue;
        const StringView text = RunText(document, page, run);
        Cp position_x = run.x;
        for (std::size_t at = 0; at < text.Size();) {
            const std::uint32_t codepoint = DecodeUtf8(text, at);
            position_x += CharWidth(run.font, codepoint, run.size) + (codepoint == ' ' ? run.word_spacing : 0);
            const auto offset = static_cast<std::uint32_t>(run.start + at);
            if (offset > limit) break;
            const Cp distance = x > position_x ? x - position_x : position_x - x;
            if (distance < best_distance) {
                best_distance = distance;
                best = Position{current.start.block, current.start.cell, offset};
            }
        }
    }
    return best;
}

Position Layout::HitTest(const Document& document, std::uint32_t page, Cp x, Cp y) const {
    if (page >= pages.GetSize()) page = pages.IsEmpty() ? 0 : static_cast<std::uint32_t>(pages.GetSize() - 1);
    if (pages.IsEmpty()) return Position{};
    const LaidPage& laid = pages[page];
    // Ligne sous le point, sinon la plus proche verticalement ; parmi les
    // lignes a la meme hauteur (cellules d'un tableau), la plus proche en x.
    std::uint32_t best = NO_LINE;
    Cp best_distance = 0;
    for (std::size_t index = 0; index < laid.lines.GetSize(); ++index) {
        const LaidLine& line = laid.lines[index];
        Cp vertical = 0;
        if (y < line.top) vertical = line.top - y;
        if (y >= line.top + line.height) vertical = y - (line.top + line.height) + 1;
        Cp horizontal = 0;
        if (x < line.left) horizontal = line.left - x;
        if (x > line.right) horizontal = x - line.right;
        const Cp distance = vertical * 4 + horizontal;
        if (best == NO_LINE || distance < best_distance) {
            best = static_cast<std::uint32_t>(index);
            best_distance = distance;
        }
    }
    if (best == NO_LINE) {
        // Page sans ligne : la fin de la page precedente.
        for (std::uint32_t previous = page; previous > 0; --previous) {
            const LaidPage& before = pages[previous - 1];
            if (!before.lines.IsEmpty()) {
                return InLine(document, previous - 1, static_cast<std::uint32_t>(before.lines.GetSize() - 1), 1 << 30);
            }
        }
        return Position{};
    }
    return InLine(document, page, best, x);
}

Position Layout::Vertical(const Document& document, const Position& position, Cp goal_x, bool down, bool& moved) const {
    moved = false;
    std::uint32_t page = 0;
    std::uint32_t line = 0;
    if (!Find(position, page, line)) return position;
    const LaidLine origin = pages[page].lines[line];
    std::uint32_t target_page = page;
    std::uint32_t target_line = line;
    while (true) {
        if (down) {
            if (target_line + 1 < pages[target_page].lines.GetSize()) {
                ++target_line;
            } else {
                std::uint32_t next = target_page + 1;
                while (next < pages.GetSize() && pages[next].lines.IsEmpty()) ++next;
                if (next >= pages.GetSize()) return position;
                target_page = next;
                target_line = 0;
            }
        } else {
            if (target_line > 0) {
                --target_line;
            } else {
                std::uint32_t previous = target_page;
                while (previous > 0 && pages[previous - 1].lines.IsEmpty()) --previous;
                if (previous == 0) return position;
                target_page = previous - 1;
                target_line = static_cast<std::uint32_t>(pages[target_page].lines.GetSize() - 1);
            }
        }
        const LaidLine& candidate = pages[target_page].lines[target_line];
        // Les lignes d'un meme objet (sommaire) et celles d'une meme ligne de
        // tableau (cellules voisines a la meme hauteur) sont sautees.
        if (origin.object && candidate.object && candidate.start.block == origin.start.block) continue;
        if (candidate.start.block == origin.start.block && candidate.start.cell != origin.start.cell &&
            candidate.top == origin.top) {
            continue;
        }
        break;
    }
    moved = true;
    // Dans un tableau, rester dans la colonne : la ligne la plus proche de goal_x.
    const LaidLine& chosen = pages[target_page].lines[target_line];
    std::uint32_t best = target_line;
    Cp best_distance = 1 << 30;
    for (std::size_t index = 0; index < pages[target_page].lines.GetSize(); ++index) {
        const LaidLine& other = pages[target_page].lines[index];
        if (other.top != chosen.top || other.start.block != chosen.start.block) continue;
        Cp distance = 0;
        if (goal_x < other.left) distance = other.left - goal_x;
        if (goal_x > other.right) distance = goal_x - other.right;
        if (distance < best_distance) {
            best_distance = distance;
            best = static_cast<std::uint32_t>(index);
        }
    }
    (void)document;
    return InLine(document, target_page, best, goal_x);
}

Position Layout::LineStart(const Position& position) const {
    std::uint32_t page = 0;
    std::uint32_t line = 0;
    if (!Find(position, page, line)) return position;
    return pages[page].lines[line].start;
}

Position Layout::LineEnd(const Position& position) const {
    std::uint32_t page = 0;
    std::uint32_t line = 0;
    if (!Find(position, page, line)) return position;
    const LaidLine& current = pages[page].lines[line];
    if (current.object) return current.start;
    return Position{current.start.block, current.start.cell, current.last ? current.end : current.content_end};
}

} /* namespace aura::doc */
