#include "ui/widgets/icon.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Icon::Draw(gfx::Canvas& canvas, const Theme& theme) {
    (void)theme;
    DrawIcon(canvas, m_glyph, m_bounds, m_has_color ? m_color : ForegroundOr(theme.palette.text));
}

gfx::Size<std::int32_t> Icon::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{24, 24};
}

} /* namespace aura::ui */
