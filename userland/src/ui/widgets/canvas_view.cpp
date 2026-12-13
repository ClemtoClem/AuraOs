#include "ui/widgets/canvas_view.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

// TEXTE, DOCUMENTS, IMAGES

void CanvasView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) return;
    PaintBackground(canvas, theme);
    canvas.PushClip(m_bounds);
    if (m_draw != nullptr) {
        m_draw(m_draw_context, canvas, m_bounds, theme);
    }
    canvas.PopClip();
}

} /* namespace aura::ui */
