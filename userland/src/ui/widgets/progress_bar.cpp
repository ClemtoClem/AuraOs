#include "ui/widgets/progress_bar.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void ProgressBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }
    const std::int32_t radius = m_bounds.height / 2;
    canvas.FillRoundedRect(m_bounds, radius, theme.palette.surface_alt);
    const std::int32_t filled =
        (m_bounds.width * static_cast<std::int32_t>(m_value)) / 100;
    if (filled > 0) {
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, filled,
                                        m_bounds.height},
                               radius, theme.palette.accent);
    }
    canvas.DrawRoundedRect(m_bounds, radius, theme.palette.border);
}

gfx::Size<std::int32_t> ProgressBar::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{available.width, 10};
}

} /* namespace aura::ui */
