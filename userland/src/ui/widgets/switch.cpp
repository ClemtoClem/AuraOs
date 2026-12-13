#include "ui/widgets/switch.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Switch::Draw(gfx::Canvas& canvas, const Theme& theme) {
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, m_bounds.width - 52, m_bounds.height},
           m_label.View(), theme.palette.text);
    const gfx::Rect<std::int32_t> track{m_bounds.Right() - 44, m_bounds.y + (m_bounds.height - 22) / 2,
                          44, 22};
    canvas.FillRoundedRect(track, 11, m_on ? theme.palette.accent : theme.palette.control);
    Circle(canvas, {m_on ? track.Right() - 11 : track.x + 11, track.y + 11}, 8,
           theme.palette.text, true);
}

bool Switch::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        m_on = !m_on;
        NotifyChange();
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> Switch::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{160, 28};
}

} /* namespace aura::ui */
