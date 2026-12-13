#include "ui/widgets/grid.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void Grid::SetColumns(std::int32_t min_width, std::int32_t max_columns) {
    m_min_column_width = min_width > 0 ? min_width : 1;
    m_max_columns = max_columns > 0 ? max_columns : 1;
}

void Grid::Arrange(gfx::Rect<std::int32_t> bounds) {
    Widget::Arrange(bounds);
    m_columns = 1;
    if (m_min_column_width > 0) {
        m_columns = bounds.width / m_min_column_width;
    }
    if (m_columns < 1) m_columns = 1;
    if (m_columns > m_max_columns) m_columns = m_max_columns;
    if (m_count == 0) return;
    const std::int32_t gap = m_style.gap;
    const std::int32_t columns = m_columns;
    const auto rows = static_cast<std::int32_t>((static_cast<std::int32_t>(m_count) + columns - 1) / columns);
    const std::int32_t cell_width = (bounds.width - gap * (columns - 1)) / columns;
    const std::int32_t cell_height = rows > 0 ? bounds.height / rows : bounds.height;
    for (std::size_t index = 0; index < m_count; ++index) {
        const auto column = static_cast<std::int32_t>(index) % columns;
        const auto row = static_cast<std::int32_t>(index) / columns;
        m_children[index]->Arrange(gfx::Rect<std::int32_t>{
            bounds.x + column * (cell_width + gap),
            bounds.y + row * (cell_height + gap),
            cell_width, cell_height - gap,
        });
    }
}

} /* namespace aura::ui */
