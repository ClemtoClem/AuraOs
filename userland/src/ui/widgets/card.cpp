#include "ui/widgets/card.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void Card::Draw(gfx::Canvas& canvas, const Theme& theme) {
    for (std::int32_t index = 1; index <= m_elevation; ++index) {
        canvas.FillRectBlend(gfx::Rect<std::int32_t>{m_bounds.x + index, m_bounds.y + index * 2,
                                       m_bounds.width, m_bounds.height},
                             theme.palette.shadow);
    }
    if (m_style.background.alpha == 0) {
        m_style.background = theme.palette.surface;
    }
    PaintBackground(canvas, theme);
    if (m_hovered) {
        canvas.FillRectBlend(m_bounds, theme.palette.surface_hover.WithAlpha(40));
    }
    Container::Draw(canvas, theme);
}

bool Card::OnEvent(const Event& event) {
    if (event.type == EventType::MouseMove) {
        m_hovered = Bounds().Contains(event.position);
        return m_hovered;
    }
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        SetFocus(true);
        return true;
    }
    if (event.type == EventType::MouseUp && Bounds().Contains(event.position)) {
        NotifyClick();
        return true;
    }
    return Container::OnEvent(event);
}

} /* namespace aura::ui */
