#include "ui/widgets/image_view.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void ImageView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface_alt);
    if (m_state == State::Error) {
        TextIn(canvas, m_bounds, "Image indisponible", theme.palette.danger,
               Alignment::Center);
    } else if (m_state == State::Empty) {
        TextIn(canvas, m_bounds, "Aucune image", theme.palette.text_dim,
               Alignment::Center);
    } else {
        DrawIcon(canvas, IconButton::Icon::Star,
                 gfx::Rect<std::int32_t>{m_bounds.x + m_bounds.width / 2 - 24,
                           m_bounds.y + m_bounds.height / 2 - 24, 48, 48},
                 theme.palette.accent);
        TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.Bottom() - 24, m_bounds.width, 20},
               m_path.View(), theme.palette.text_dim, Alignment::Center);
    }
}

} /* namespace aura::ui */
