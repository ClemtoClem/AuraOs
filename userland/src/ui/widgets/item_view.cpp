#include "ui/widgets/item_view.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void ItemView::SetSelected(std::size_t index, bool selected) {
    if (index >= m_count) return;
    if (selected) {
        m_selected = index;
    } else if (m_selected == index) {
        m_selected = 0;
    }
}

void ItemView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    if (m_count == 0) {
        TextIn(canvas, m_bounds, "Aucun element", theme.palette.text_dim,
               Alignment::Center);
        return;
    }
    if (m_mode == ItemViewMode::List) {
        const std::int32_t row_height = 32;
        const std::size_t visible = static_cast<std::size_t>(m_bounds.height / row_height);
        const std::size_t start = m_scroll > 0
                                      ? static_cast<std::size_t>(m_scroll / row_height)
                                      : 0;
        for (std::size_t row = 0; row < visible && start + row < m_count; ++row) {
            const std::size_t index = start + row;
            const gfx::Rect<std::int32_t> line{m_bounds.x + 4, m_bounds.y + 4 +
                                     static_cast<std::int32_t>(row) * row_height,
                                 m_bounds.width - 8, row_height};
            if (index == m_selected) {
                canvas.FillRoundedRect(line, 4, theme.palette.selection);
            }
            aura::kernel::lib::BasicText<96> title;
            aura::kernel::lib::BasicText<64> subtitle;
            if (m_source != nullptr) m_source(m_source_context, index, title, subtitle);
            TextIn(canvas, line.Inset(6), title.View(), theme.palette.text);
        }
    } else {
        const std::int32_t tile = 104;
        const std::int32_t columns = m_bounds.width / tile > 0 ? m_bounds.width / tile : 1;
        for (std::size_t index = 0; index < m_count; ++index) {
            const auto column = static_cast<std::int32_t>(index) % columns;
            const auto row = static_cast<std::int32_t>(index) / columns;
            const gfx::Rect<std::int32_t> cell{m_bounds.x + column * tile + 4,
                                 m_bounds.y + row * tile + 4, tile - 8, tile - 8};
            if (index == m_selected) {
                canvas.FillRoundedRect(cell, 6, theme.palette.selection);
            }
            aura::kernel::lib::BasicText<96> title;
            aura::kernel::lib::BasicText<64> subtitle;
            if (m_source != nullptr) m_source(m_source_context, index, title, subtitle);
            canvas.FillRoundedRect(gfx::Rect<std::int32_t>{cell.x + cell.width / 4, cell.y + 10,
                                             cell.width / 2, cell.height / 2},
                                   6, theme.palette.surface_alt);
            TextIn(canvas, gfx::Rect<std::int32_t>{cell.x, cell.Bottom() - 22, cell.width, 22},
                   title.View(), theme.palette.text, Alignment::Center);
        }
    }
}

bool ItemView::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position) &&
        m_count != 0) {
        const std::int32_t row_height = m_mode == ItemViewMode::List ? 32 : 104;
        if (m_mode == ItemViewMode::List) {
            const std::size_t index = static_cast<std::size_t>(
                (event.position.y - m_bounds.y + m_scroll) / row_height);
            if (index < m_count) {
                m_selected = index;
                NotifyChange();
                return true;
            }
        } else {
            const std::int32_t tile = 104;
            const std::int32_t columns = m_bounds.width / tile > 0 ? m_bounds.width / tile : 1;
            const std::int32_t column = (event.position.x - m_bounds.x) / tile;
            const std::int32_t row = (event.position.y - m_bounds.y) / tile;
            const std::size_t index = static_cast<std::size_t>(row * columns + column);
            if (index < m_count) {
                m_selected = index;
                NotifyChange();
                return true;
            }
        }
    }
    if (event.type == EventType::Wheel && Bounds().Contains(event.position)) {
        m_scroll -= event.wheel * 24;
        if (m_scroll < 0) m_scroll = 0;
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> ItemView::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

} /* namespace aura::ui */
