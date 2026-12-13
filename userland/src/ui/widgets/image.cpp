#include "ui/widgets/image.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Image::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface_alt);
    DrawIcon(canvas, IconButton::Icon::Star,
             gfx::Rect<std::int32_t>{m_bounds.x + m_bounds.width / 2 - 18,
                       m_bounds.y + m_bounds.height / 2 - 18, 36, 36},
             theme.palette.accent);
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.Bottom() - 20, m_bounds.width, 18},
           m_path.View(), theme.palette.text_dim, Alignment::Center);
}

gfx::Size<std::int32_t> Image::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

} /* namespace aura::ui */
