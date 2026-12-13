#include "ui/widgets/remote_view.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void RemoteView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    const char* label = "Deconnecte";
    gfx::Color color = theme.palette.text_dim;
    switch (m_status) {
    case Status::Connecting: label = "Connexion..."; color = theme.palette.warning; break;
    case Status::Connected: label = "Connecte"; color = theme.palette.success; break;
    case Status::Error: label = "Erreur"; color = theme.palette.danger; break;
    case Status::Empty: break;
    }
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, m_bounds.width, 30}, label,
           color, Alignment::Center);
    if (!m_text.Empty()) {
        TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + 8, m_bounds.y + 36, m_bounds.width - 16,
                                 m_bounds.height - 40},
               m_text.View(), theme.palette.text_dim);
    }
}

} /* namespace aura::ui */
