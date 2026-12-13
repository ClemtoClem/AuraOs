#include "ui/widgets/canvas_widget.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void CanvasWidget::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (m_draw != nullptr) {
        m_draw(canvas, m_bounds, theme, m_context);
    } else {
        canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface_alt);
    }
}

bool CanvasWidget::OnEvent(const Event& event) {
    return m_event != nullptr ? m_event(event, m_context) : false;
}

} /* namespace aura::ui */
