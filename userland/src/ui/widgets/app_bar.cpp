#include "ui/widgets/app_bar.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void AppBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRect(m_bounds, theme.palette.surface_alt);
    if (m_back != BackMode::Never) {
        canvas.DrawLine({m_bounds.x + 16, m_bounds.y + m_bounds.height / 2},
                        {m_bounds.x + 28, m_bounds.y + m_bounds.height / 2 - 8},
                        theme.palette.text, 2);
        canvas.DrawLine({m_bounds.x + 16, m_bounds.y + m_bounds.height / 2},
                        {m_bounds.x + 28, m_bounds.y + m_bounds.height / 2 + 8},
                        theme.palette.text, 2);
    }
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + 40, m_bounds.y, m_bounds.width - 48,
                             m_bounds.height},
           m_title.View(), theme.palette.text);
}

bool AppBar::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position) &&
        event.position.x < m_bounds.x + 40 && m_back != BackMode::Never) {
        if (m_on_back != nullptr) m_on_back(m_back_context, *this);
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> AppBar::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 44};
}

} /* namespace aura::ui */
