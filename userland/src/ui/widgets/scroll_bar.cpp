#include "ui/widgets/scroll_bar.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void ScrollBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (m_orientation == Orientation::Vertical) {
        canvas.FillRoundedRect(m_bounds, 4, theme.palette.track);
        const std::int32_t height = m_bounds.height *
            (m_page_ratio < 50 ? 50 : m_page_ratio) / 1000;
        const std::int32_t travel = m_bounds.height - height;
        const std::int32_t y = m_bounds.y + travel * m_value / 1000;
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{m_bounds.x, y, m_bounds.width, height}, 4,
                               theme.palette.control_hover);
    } else {
        canvas.FillRoundedRect(m_bounds, 4, theme.palette.track);
        const std::int32_t width = m_bounds.width *
            (m_page_ratio < 50 ? 50 : m_page_ratio) / 1000;
        const std::int32_t travel = m_bounds.width - width;
        const std::int32_t x = m_bounds.x + travel * m_value / 1000;
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{x, m_bounds.y, width, m_bounds.height}, 4,
                               theme.palette.control_hover);
    }
}

bool ScrollBar::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        if (m_orientation == Orientation::Vertical) {
            m_value = (event.position.y - m_bounds.y) * 1000 /
                      (m_bounds.height > 0 ? m_bounds.height : 1);
        } else {
            m_value = (event.position.x - m_bounds.x) * 1000 /
                      (m_bounds.width > 0 ? m_bounds.width : 1);
        }
        if (m_value < 0) m_value = 0;
        if (m_value > 1000) m_value = 1000;
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> ScrollBar::Measure(gfx::Size<std::int32_t> available) const {
    return m_orientation == Orientation::Vertical ? gfx::Size<std::int32_t>{8, available.height}
                                                   : gfx::Size<std::int32_t>{available.width, 8};
}

} /* namespace aura::ui */
