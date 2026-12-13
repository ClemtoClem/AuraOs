#include "ui/widgets/icon_button.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void IconButton::Draw(gfx::Canvas& canvas, const Theme& theme) {
    const bool hovered = Hovered();
    const gfx::Color bg = hovered ? theme.palette.surface_hover : theme.palette.transparent;
    if (bg.alpha != 0) {
        Circle(canvas, {m_bounds.x + m_bounds.width / 2, m_bounds.y + m_bounds.height / 2},
               m_bounds.width / 2, bg, true);
    }
    DrawIcon(canvas, m_icon, m_bounds, ForegroundOr(theme.palette.text));
}

gfx::Size<std::int32_t> IconButton::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{34, 34};
}

} /* namespace aura::ui */
