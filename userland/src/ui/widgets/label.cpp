#include "ui/widgets/label.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

gfx::Color Label::ColorFor(const Theme& theme) const {
    switch (m_role) {
    case Role::Dim:
        return theme.palette.text_dim;
    case Role::Accent:
        return theme.palette.accent;
    case Role::Success:
        return theme.palette.success;
    case Role::Danger:
        return theme.palette.danger;
    case Role::Warning:
        return theme.palette.warning;
    case Role::Normal:
        break;
    }
    return theme.palette.text;
}

void Label::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }
    PaintBackground(canvas, theme);
    const std::int32_t width = gfx::Canvas::TextWidth(m_text.View(), m_scale);
    std::int32_t x = m_bounds.x;
    if (m_centered) {
        x += (m_bounds.width - width) / 2;
    }
    const std::int32_t y = m_bounds.y + (m_bounds.height - gfx::Canvas::LineHeight(m_scale)) / 2;
    canvas.DrawTextClipped(m_bounds, x, y, m_text.View(), ColorFor(theme), m_scale);
    if (m_bold) {
        canvas.DrawTextClipped(m_bounds, x + 1, y, m_text.View(), ColorFor(theme),
                               m_scale);
    }
}

gfx::Size<std::int32_t> Label::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{gfx::Canvas::TextWidth(m_text.View(), m_scale),
                                   gfx::Canvas::LineHeight(m_scale)};
}

} /* namespace aura::ui */
