#include "ui/widgets/toast.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Toast::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible_toast) return;
    const std::int32_t width = gfx::Canvas::TextWidth(m_text.View()) + 32;
    const gfx::Rect<std::int32_t> box{canvas.Width() / 2 - width / 2, canvas.Height() - 80,
                        width, 34};
    canvas.FillRoundedRect(box, 8, theme.palette.surface_alt);
    TextIn(canvas, box, m_text.View(), theme.palette.text, Alignment::Center);
}

} /* namespace aura::ui */
