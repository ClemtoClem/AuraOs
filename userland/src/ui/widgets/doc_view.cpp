#include "ui/widgets/doc_view.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void DocView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.background_alt);
    if (m_pages == 0) {
        TextIn(canvas, m_bounds, "Aucun document", theme.palette.text_dim,
               Alignment::Center);
        return;
    }
    const gfx::Rect<std::int32_t> page{m_bounds.x + 24, m_bounds.y + 16, m_bounds.width - 48,
                         m_bounds.height - 32};
    canvas.FillRect(page, theme.palette.surface);
    canvas.DrawRect(page, theme.palette.border);
    aura::kernel::lib::BasicText<32> label;
    label.Append("Page ");
    label.AppendSigned(m_current + 1);
    label.Append(" / ");
    label.AppendSigned(m_pages);
    TextIn(canvas, gfx::Rect<std::int32_t>{page.x, page.Bottom() - 24, page.width, 20}, label.View(),
           theme.palette.text_dim, Alignment::Center);
}

} /* namespace aura::ui */
