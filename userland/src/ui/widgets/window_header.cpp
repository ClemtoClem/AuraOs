#include "ui/widgets/window_header.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void WindowHeader::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRect(m_bounds, theme.palette.surface_alt);
    if (!m_icon.Empty()) {
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{m_bounds.x + 8, m_bounds.y + 7, 18, 18}, 4,
                               theme.palette.accent);
        TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + 8, m_bounds.y + 7, 18, 18}, m_icon.View(),
               theme.palette.text, Alignment::Center);
    }
    const std::int32_t title_x = m_bounds.x + (m_icon.Empty() ? 10 : 34);
    TextIn(canvas, gfx::Rect<std::int32_t>{title_x, m_bounds.y, m_bounds.width - title_x - 80,
                             m_bounds.height},
           m_title.View(), theme.palette.text, m_title_align);
    if (m_system_buttons) {
        for (std::int32_t index = 0; index < 3; ++index) {
            Circle(canvas, {m_bounds.Right() - 18 - index * 20, m_bounds.y + m_bounds.height / 2},
                   5, index == 0 ? theme.palette.danger : theme.palette.text_dim, true);
        }
    }
}

bool WindowHeader::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && m_system_buttons &&
        Bounds().Contains(event.position)) {
        const std::int32_t x = event.position.x;
        if (x >= m_bounds.Right() - 28 && m_close != nullptr) {
            m_close(m_close_context, *this);
            return true;
        }
        if (x >= m_bounds.Right() - 48 && m_maximize != nullptr) {
            m_maximize(m_maximize_context, *this);
            return true;
        }
        if (x >= m_bounds.Right() - 68 && m_minimize != nullptr) {
            m_minimize(m_minimize_context, *this);
            return true;
        }
    }
    return false;
}

gfx::Size<std::int32_t> WindowHeader::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 32};
}

} /* namespace aura::ui */
