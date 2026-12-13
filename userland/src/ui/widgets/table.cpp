#include "ui/widgets/table.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

// TABLE, ITEMVIEW, MENUS CONTEXTUELS

void Table::SetColumns(const aura::kernel::lib::StringView* headers, std::size_t count) {
    if (count > MAX_COLUMNS) count = MAX_COLUMNS;
    m_columns = count;
    for (std::size_t index = 0; index < count; ++index) {
        m_headers[index].Assign(headers[index]);
    }
}

std::int32_t Table::AddRow(const aura::kernel::lib::StringView* cells, std::size_t count) {
    if (m_row_count >= MAX_ROWS) return -1;
    const auto row = static_cast<std::int32_t>(m_row_count++);
    if (count > m_columns) count = m_columns;
    for (std::size_t index = 0; index < count; ++index) {
        m_cells[row][index].Assign(cells[index]);
    }
    return row;
}

void Table::Clear() {
    m_row_count = 0;
    m_selected = -1;
}

void Table::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    if (m_columns == 0) return;
    const std::int32_t column_width = m_bounds.width / static_cast<std::int32_t>(m_columns);
    const std::int32_t header_height = 28;
    canvas.FillRect(gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, m_bounds.width, header_height},
                    theme.palette.surface_alt);
    for (std::size_t column = 0; column < m_columns; ++column) {
        TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + static_cast<std::int32_t>(column) * column_width,
                                 m_bounds.y, column_width, header_height},
               m_headers[column].View(), theme.palette.text_dim);
    }
    for (std::size_t row = 0; row < m_row_count; ++row) {
        const gfx::Rect<std::int32_t> line{m_bounds.x, m_bounds.y + header_height +
                                 static_cast<std::int32_t>(row) * 24,
                             m_bounds.width, 24};
        if (static_cast<std::int32_t>(row) == m_selected) {
            canvas.FillRect(line, theme.palette.selection);
        }
        for (std::size_t column = 0; column < m_columns; ++column) {
            TextIn(canvas, gfx::Rect<std::int32_t>{line.x + static_cast<std::int32_t>(column) * column_width + 6,
                                     line.y, column_width - 8, line.height},
                   m_cells[row][column].View(), theme.palette.text);
        }
    }
}

bool Table::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position) &&
        m_selectable) {
        const std::int32_t row = (event.position.y - m_bounds.y - 28) / 24;
        if (row >= 0 && row < static_cast<std::int32_t>(m_row_count)) {
            m_selected = row;
            NotifyChange();
            return true;
        }
    }
    return false;
}

gfx::Size<std::int32_t> Table::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 28 + static_cast<std::int32_t>(m_row_count) * 24};
}

} /* namespace aura::ui */
