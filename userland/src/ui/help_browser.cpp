#include "ui/help_browser.hpp"

#include "gfx/font_system.hpp"
#include "shell/highlight.hpp"
#include "ui/text_style.hpp"

namespace aura::ui {

namespace {

    using aura::kernel::lib::StringView;
    using shell::CommandInfo;
    using shell::CommandKind;

    constexpr std::size_t MAX_LINE = 512;

    [[nodiscard]] std::size_t Columns(StringView text) {
        std::size_t columns = 0;
        for (std::size_t index = 0; index < text.Size(); ++index) {
            if ((static_cast<unsigned char>(text[index]) & 0xC0u) != 0x80u) ++columns;
        }
        return columns;
    }

    /// Octet ou commence la colonne `column` de `text`.
    [[nodiscard]] std::size_t ByteAtColumn(StringView text, std::size_t column) {
        std::size_t index = 0;
        while (index < text.Size()) {
            if ((static_cast<unsigned char>(text[index]) & 0xC0u) != 0x80u) {
                if (column == 0) return index;
                --column;
            }
            ++index;
        }
        return text.Size();
    }

    /**
     * Ecrit des lignes dans un panneau, avec retour a la ligne aux espaces et
     * defilement : seules les lignes visibles sont dessinees, toutes sont
     * comptees (pour borner le defilement).
     */
    class PaneWriter {
    public:
        PaneWriter(gfx::Canvas& canvas, const Theme& theme, gfx::Rect<std::int32_t> area,
                   std::int32_t cell_width, std::int32_t cell_height, std::size_t scroll)
            : m_canvas(canvas), m_theme(theme), m_area(area), m_cell_width(cell_width),
              m_cell_height(cell_height), m_scroll(scroll) {
            m_columns = static_cast<std::size_t>(area.width > 0 ? area.width / cell_width : 0);
            m_rows = static_cast<std::size_t>(area.height > 0 ? area.height / cell_height : 0);
            if (m_columns == 0) m_columns = 1;
        }

        /// Paragraphe de meme style, coupe aux espaces et aux `\n` ; `indent` en colonnes.
        void Paragraph(StringView text, std::uint8_t style, std::size_t indent = 0) {
            if (text.Empty()) return;
            std::size_t start = 0;
            for (std::size_t index = 0; index <= text.Size(); ++index) {
                if (index < text.Size() && text[index] != '\n') continue;
                Wrapped(text.Sub(start, index - start), style, indent);
                start = index + 1;
            }
        }

        /// Code colore, une ligne d'ecran par ligne de `text` (coupee a la largeur).
        void Code(StringView text, std::size_t indent = 0) {
            std::size_t start = 0;
            for (std::size_t index = 0; index <= text.Size(); ++index) {
                if (index < text.Size() && text[index] != '\n') continue;
                CodeLine(text.Sub(start, index - start), indent);
                start = index + 1;
            }
        }

        void Blank() { Emit(StringView{}, nullptr, 0, 0); }

        [[nodiscard]] std::size_t Lines() const { return m_line; }
        [[nodiscard]] std::size_t Rows() const { return m_rows; }

    private:
        void Wrapped(StringView text, std::uint8_t style, std::size_t indent) {
            if (text.Empty()) {
                Blank();
                return;
            }
            const std::size_t width = m_columns > indent + 4 ? m_columns - indent : 4;
            while (!text.Empty()) {
                std::size_t take = ByteAtColumn(text, width);
                if (take < text.Size()) {
                    std::size_t space = take;
                    while (space > 0 && text[space] != ' ') --space;
                    if (space > 0) take = space;
                }
                Emit(text.Sub(0, take), nullptr, style, indent);
                text = text.Sub(take, text.Size() - take);
                while (!text.Empty() && text[0] == ' ') text = text.Sub(1, text.Size() - 1);
            }
        }

        void CodeLine(StringView text, std::size_t indent) {
            if (text.Size() > MAX_LINE) text = text.Sub(0, MAX_LINE);
            shell::SyntaxStyle syntax[MAX_LINE];
            shell::Highlight(text, syntax);
            std::uint8_t styles[MAX_LINE];
            for (std::size_t index = 0; index < text.Size(); ++index) styles[index] = StyleByte(syntax[index]);
            const std::size_t width = m_columns > indent ? m_columns - indent : 1;
            std::size_t offset = 0;
            while (offset < text.Size()) {
                const StringView rest = text.Sub(offset, text.Size() - offset);
                const std::size_t take = ByteAtColumn(rest, width);
                Emit(rest.Sub(0, take), styles + offset, 0, indent);
                offset += take == 0 ? rest.Size() : take;
            }
            if (text.Empty()) Blank();
        }

        void Emit(StringView text, const std::uint8_t* styles, std::uint8_t style, std::size_t indent) {
            const std::size_t line = m_line++;
            if (line < m_scroll || line >= m_scroll + m_rows) return;
            const std::int32_t y = m_area.y + static_cast<std::int32_t>(line - m_scroll) * m_cell_height;
            std::int32_t x = m_area.x + static_cast<std::int32_t>(indent) * m_cell_width;
            const gfx::Rect<std::int32_t> clip{m_area.x, y, m_area.width, m_cell_height};
            std::size_t start = 0;
            while (start < text.Size()) {
                const std::uint8_t run_style = styles != nullptr ? styles[start] : style;
                std::size_t end = start + 1;
                while (end < text.Size() && (styles == nullptr || styles[end] == run_style)) ++end;
                const StringView run = text.Sub(start, end - start);
                m_canvas.DrawTextClipped(clip, x, y, run, StyleColor(m_theme, run_style));
                x += static_cast<std::int32_t>(Columns(run)) * m_cell_width;
                start = end;
            }
        }

        gfx::Canvas& m_canvas;
        const Theme& m_theme;
        gfx::Rect<std::int32_t> m_area;
        std::int32_t m_cell_width;
        std::int32_t m_cell_height;
        std::size_t m_scroll;
        std::size_t m_columns = 1;
        std::size_t m_rows = 0;
        std::size_t m_line = 0;
    };

    [[nodiscard]] bool IsKey(const Event& event, Key key) {
        return event.key == static_cast<std::uint32_t>(key);
    }

} /* namespace */

HelpBrowser::HelpBrowser() {
    m_query.SetMaxLength(64);
    Refilter();
}

void HelpBrowser::Open(StringView query) {
    m_query.SetText(query);
    m_detail_scroll = 0;
    Refilter();
}

void HelpBrowser::SetQuery(StringView query) {
    m_query.SetText(query);
    Refilter();
}

void HelpBrowser::Refilter() {
    m_row_count = 0;
    m_match_count = 0;
    const StringView query = m_query.Text();
    StringView previous_title;
    int best_score = 0;
    std::size_t best_row = 0;
    for (std::size_t index = 0; index < shell::CommandCount() && m_row_count < MAX_ROWS; ++index) {
        const CommandInfo& info = shell::CommandAt(index);
        const int score = shell::MatchCommand(info, query);
        if (score == 0) continue;
        const StringView title = shell::GroupTitle(info);
        if (!(title == previous_title)) {
            if (m_row_count + 1 >= MAX_ROWS) break;
            m_rows[m_row_count++] = Row{static_cast<std::uint16_t>(index), true};
            previous_title = title;
        }
        // Le nom exact l'emporte, puis le premier meilleur score.
        const int rank = StringView{info.name} == query ? 4 : score;
        if (rank > best_score) {
            best_score = rank;
            best_row = m_row_count;
        }
        m_rows[m_row_count++] = Row{static_cast<std::uint16_t>(index), false};
        ++m_match_count;
    }
    m_selected_row = best_row;
    m_list_scroll = 0;
    m_detail_scroll = 0;
    EnsureVisible();
    PrepareInsertion();
}

const CommandInfo* HelpBrowser::Selected() const {
    if (m_match_count == 0 || m_selected_row >= m_row_count || m_rows[m_selected_row].header) return nullptr;
    return &shell::CommandAt(m_rows[m_selected_row].command);
}

void HelpBrowser::SelectNext(std::int32_t delta) {
    if (m_match_count == 0) return;
    std::size_t row = m_selected_row;
    const bool forward = delta > 0;
    std::int32_t steps = forward ? delta : -delta;
    while (steps > 0) {
        std::size_t candidate = row;
        bool found = false;
        while (forward ? candidate + 1 < m_row_count : candidate > 0) {
            candidate = forward ? candidate + 1 : candidate - 1;
            if (!m_rows[candidate].header) {
                found = true;
                break;
            }
        }
        if (!found) break;
        row = candidate;
        --steps;
    }
    if (row != m_selected_row) {
        m_selected_row = row;
        m_detail_scroll = 0;
    }
    EnsureVisible();
    PrepareInsertion();
}

void HelpBrowser::EnsureVisible() {
    const std::size_t visible = m_list_rows == 0 ? 1 : m_list_rows;
    // Le titre de groupe au-dessus de la premiere commande reste visible.
    std::size_t top = m_selected_row;
    if (top > 0 && m_rows[top - 1].header) --top;
    if (top < m_list_scroll) m_list_scroll = top;
    if (m_selected_row >= m_list_scroll + visible) m_list_scroll = m_selected_row + 1 - visible;
}

void HelpBrowser::PrepareInsertion() {
    m_insertion.Clear();
    const CommandInfo* info = Selected();
    if (info == nullptr) return;
    switch (info->kind) {
    case CommandKind::Keyword:
    case CommandKind::Type:
        m_insertion = info->Member();
        m_insertion.PushBack(' ');
        return;
    case CommandKind::Guide:
        // Un guide insere son exemple, pret a executer ou a modifier.
        m_insertion = StringView{info->example};
        return;
    case CommandKind::TextMethod:
    case CommandKind::ListMethod:
    case CommandKind::TableMethod:
        m_insertion.PushBack('.');
        m_insertion.Append(info->Member());
        break;
    default:
        m_insertion = StringView{info->name};
        break;
    }
    m_insertion.Append(info->HasParameters() ? "(" : "()");
}

std::int32_t HelpBrowser::RowAt(gfx::Point<std::int32_t> point) const {
    if (!m_list_area.Contains(point) || m_cell_height <= 0) return -1;
    const std::size_t row = m_list_scroll + static_cast<std::size_t>((point.y - m_list_area.y) / m_cell_height);
    return row < m_row_count ? static_cast<std::int32_t>(row) : -1;
}

HelpBrowser::Action HelpBrowser::HandleEvent(const Event& event) {
    if (event.type == EventType::Wheel) {
        if (m_detail_area.Contains(event.position)) {
            const std::int32_t amount = event.wheel * 3;
            if (amount > 0) {
                m_detail_scroll = m_detail_scroll > static_cast<std::size_t>(amount)
                                      ? m_detail_scroll - static_cast<std::size_t>(amount)
                                      : 0;
            } else {
                m_detail_scroll += static_cast<std::size_t>(-amount);
                const std::size_t maximum = m_detail_lines > m_detail_rows ? m_detail_lines - m_detail_rows : 0;
                if (m_detail_scroll > maximum) m_detail_scroll = maximum;
            }
            return Action::None;
        }
        SelectNext(-event.wheel * 3);
        return Action::None;
    }
    if (event.type == EventType::MouseDown) {
        const std::int32_t row = RowAt(event.position);
        if (row >= 0 && !m_rows[row].header) {
            const bool again = static_cast<std::size_t>(row) == m_selected_row;
            m_selected_row = static_cast<std::size_t>(row);
            m_detail_scroll = 0;
            PrepareInsertion();
            // Second clic sur la ligne choisie : comme Entree.
            if (again && !m_insertion.IsEmpty()) return Action::Insert;
        }
        return Action::None;
    }
    if (event.type == EventType::MouseMove || event.type == EventType::MouseUp) return Action::None;

    if (event.type == EventType::KeyDown) {
        if (IsKey(event, Key::Escape)) {
            if (!m_query.Empty()) {
                SetQuery(StringView{});
                return Action::None;
            }
            return Action::Close;
        }
        if (event.control && (event.key | 0x20u) == 'q') return Action::Close;
        if (IsKey(event, Key::Enter)) return m_insertion.IsEmpty() ? Action::None : Action::Insert;
        if (IsKey(event, Key::Up)) {
            SelectNext(-1);
            return Action::None;
        }
        if (IsKey(event, Key::Down)) {
            SelectNext(1);
            return Action::None;
        }
        if (IsKey(event, Key::PageUp)) {
            SelectNext(-static_cast<std::int32_t>(m_list_rows > 1 ? m_list_rows - 1 : 1));
            return Action::None;
        }
        if (IsKey(event, Key::PageDown)) {
            SelectNext(static_cast<std::int32_t>(m_list_rows > 1 ? m_list_rows - 1 : 1));
            return Action::None;
        }
        if (IsKey(event, Key::Tab)) {
            SelectNext(event.shift ? -1 : 1);
            return Action::None;
        }
    }
    const std::uint32_t revision = m_query.Revision();
    const EditBuffer::Outcome outcome = m_query.HandleEvent(event);
    if (m_query.Revision() != revision) Refilter();
    return outcome == EditBuffer::Outcome::Ignored ? Action::Ignored : Action::None;
}

void HelpBrowser::Draw(gfx::Canvas& canvas, const Theme& theme, gfx::Rect<std::int32_t> area,
                       std::int32_t cell_width, std::int32_t cell_height) {
    if (cell_width < 1 || cell_height < 1) return;
    m_cell_height = cell_height;
    const gfx::Palette& palette = theme.palette;
    canvas.FillRect(area, palette.background);
    const std::int32_t columns = area.width / cell_width;
    const std::int32_t rows = area.height / cell_height;
    if (columns < 20 || rows < 6) {
        canvas.DrawTextClipped(area, area.x, area.y, "Fenetre trop petite pour l'aide",
                               palette.text_dim);
        return;
    }
    const auto row_y = [&](std::int32_t row) { return area.y + row * cell_height; };

    // --- Titre ---
    const gfx::Rect<std::int32_t> title{area.x, row_y(0), area.width, cell_height};
    canvas.FillRect(title, palette.surface_alt);
    canvas.DrawTextClipped(title, area.x + cell_width, title.y, "Aide Aura Shell", palette.accent);
    aura::kernel::lib::BasicText<48> count;
    count.AppendUnsigned(m_match_count);
    count.Append(" / ");
    count.AppendUnsigned(shell::CommandCount());
    count.Append(" commandes");
    canvas.DrawTextClipped(title, title.Right() - static_cast<std::int32_t>(count.Size() + 1) * cell_width,
                           title.y, count.View(), palette.text_dim);

    // --- Recherche ---
    const gfx::Rect<std::int32_t> search{area.x, row_y(1), area.width, cell_height};
    const StringView label{"Rechercher : "};
    canvas.DrawTextClipped(search, area.x + cell_width, search.y, label, palette.text_dim);
    const std::int32_t query_x = area.x + (1 + static_cast<std::int32_t>(label.Size())) * cell_width;
    if (m_query.Empty()) {
        canvas.DrawTextClipped(search, query_x + cell_width, search.y, "(tapez un nom : file, run, own, templates...)",
                               palette.text_dim.WithAlpha(150));
    } else {
        canvas.DrawTextClipped(search, query_x, search.y, m_query.Text(), palette.text);
    }
    const std::int32_t cursor_x =
        query_x + static_cast<std::int32_t>(Columns(m_query.Text().Sub(0, m_query.Cursor()))) * cell_width;
    canvas.FillRect(gfx::Rect<std::int32_t>{cursor_x, search.y + 1, 2, cell_height - 2}, palette.accent);

    // --- Separateurs et panneaux ---
    const std::int32_t body_top = row_y(2) + cell_height / 2;
    const std::int32_t body_rows = rows - 4;
    const std::int32_t footer_y = row_y(rows - 1);
    std::int32_t list_columns = columns * 2 / 5;
    if (list_columns < 22) list_columns = 22;
    if (list_columns > 36) list_columns = 36;
    if (list_columns > columns - 16) list_columns = columns - 16;
    const std::int32_t split_x = area.x + list_columns * cell_width;
    canvas.FillRect(gfx::Rect<std::int32_t>{area.x, body_top, area.width, 1}, palette.border);
    canvas.FillRect(gfx::Rect<std::int32_t>{area.x, footer_y - cell_height / 2, area.width, 1}, palette.border);
    canvas.FillRect(gfx::Rect<std::int32_t>{split_x, body_top, 1, footer_y - cell_height / 2 - body_top},
                    palette.border);

    m_list_area = gfx::Rect<std::int32_t>{area.x, row_y(3), list_columns * cell_width, body_rows * cell_height};
    m_detail_area = gfx::Rect<std::int32_t>{split_x + cell_width, row_y(3), area.Right() - split_x - 2 * cell_width,
                                            body_rows * cell_height};
    m_list_rows = static_cast<std::size_t>(body_rows > 0 ? body_rows : 1);
    m_detail_rows = m_list_rows;
    EnsureVisible();

    // --- Liste ---
    if (m_match_count == 0) {
        canvas.DrawTextClipped(m_list_area, m_list_area.x + cell_width, m_list_area.y, "Aucune commande",
                               palette.text_dim);
    }
    for (std::size_t visible = 0; visible < m_list_rows; ++visible) {
        const std::size_t index = m_list_scroll + visible;
        if (index >= m_row_count) break;
        const Row& row = m_rows[index];
        const CommandInfo& info = shell::CommandAt(row.command);
        const gfx::Rect<std::int32_t> line{m_list_area.x, m_list_area.y + static_cast<std::int32_t>(visible) * cell_height,
                                           m_list_area.width - cell_width / 2, cell_height};
        if (row.header) {
            canvas.DrawTextClipped(line, line.x + cell_width, line.y, shell::GroupTitle(info), palette.accent);
            continue;
        }
        const bool selected = index == m_selected_row;
        if (selected) canvas.FillRect(line, palette.selection);
        std::uint8_t style = StyleByte(shell::SyntaxStyle::Function);
        if (info.kind == CommandKind::Keyword) style = StyleByte(shell::SyntaxStyle::Keyword);
        else if (info.kind == CommandKind::Type) style = StyleByte(shell::SyntaxStyle::Type);
        else if (info.kind == CommandKind::Guide) style = StyleByte(TextStyle::Heading);
        canvas.DrawTextClipped(line, line.x + 2 * cell_width, line.y, StringView{info.name},
                               selected ? palette.text : StyleColor(theme, style));
        if (info.requires_auth) {
            canvas.DrawTextClipped(line, line.Right() - 2 * cell_width, line.y, "*", palette.warning);
        }
    }
    // Ascenseur de la liste.
    if (m_row_count > m_list_rows) {
        const std::int32_t track = m_list_area.height;
        std::int32_t thumb = static_cast<std::int32_t>(track * static_cast<std::int64_t>(m_list_rows) /
                                                       static_cast<std::int64_t>(m_row_count));
        if (thumb < cell_height) thumb = cell_height;
        const std::int32_t travel = track - thumb;
        const std::size_t maximum = m_row_count - m_list_rows;
        const std::int32_t offset = static_cast<std::int32_t>(travel * static_cast<std::int64_t>(m_list_scroll) /
                                                              static_cast<std::int64_t>(maximum));
        canvas.FillRect(gfx::Rect<std::int32_t>{split_x - 3, m_list_area.y + offset, 2, thumb}, palette.text_dim);
    }

    // --- Fiche ---
    if (const CommandInfo* info = Selected()) {
        PaneWriter writer(canvas, theme, m_detail_area, cell_width, cell_height, m_detail_scroll);
        writer.Code(StringView{info->signature});
        writer.Blank();
        writer.Paragraph(StringView{info->summary}, StyleByte(TextStyle::Normal));
        if (info->details != nullptr && info->details[0] != '\0') {
            writer.Blank();
            writer.Paragraph(StringView{info->details}, StyleByte(TextStyle::Dim));
        }
        if (info->HasParameters()) {
            writer.Blank();
            writer.Paragraph("Parametres", StyleByte(TextStyle::Heading));
            std::size_t cursor = 0;
            shell::CommandParameter parameter;
            while (shell::NextParameter(*info, cursor, parameter)) {
                aura::kernel::lib::BasicText<160> head;
                head.Append(parameter.name);
                if (parameter.optional) head.Append(" (facultatif)");
                writer.Paragraph(head.View(), StyleByte(shell::SyntaxStyle::Variable), 2);
                writer.Paragraph(parameter.description, StyleByte(TextStyle::Normal), 4);
            }
        }
        if (info->requires_auth) {
            writer.Blank();
            writer.Paragraph("Protegee : un mot de passe est demande (droit d'administration).",
                             StyleByte(TextStyle::Warning));
        }
        if (info->example != nullptr && info->example[0] != '\0') {
            writer.Blank();
            writer.Paragraph(info->kind == CommandKind::Guide ? "Exemple (Entree l'insere)" : "Exemple",
                             StyleByte(TextStyle::Heading));
            writer.Code(StringView{info->example}, 2);
        }
        writer.Blank();
        aura::kernel::lib::BasicText<96> group;
        group.Append("Categorie : ");
        group.Append(shell::GroupTitle(*info));
        writer.Paragraph(group.View(), StyleByte(TextStyle::Dim));
        m_detail_lines = writer.Lines();
        const std::size_t maximum = m_detail_lines > m_detail_rows ? m_detail_lines - m_detail_rows : 0;
        if (m_detail_scroll > maximum) m_detail_scroll = maximum;
    } else {
        m_detail_lines = 0;
    }

    // --- Aide des touches ---
    const gfx::Rect<std::int32_t> footer{area.x, footer_y, area.width, cell_height};
    canvas.DrawTextClipped(footer, area.x + cell_width, footer_y,
                           "Haut/Bas choisir   Entree inserer   Echap effacer/fermer   * mot de passe",
                           palette.text_dim);
}

} /* namespace aura::ui */
