#include "ui/widgets/slider.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Slider::SetRange(std::int32_t minimum, std::int32_t maximum) {
    m_minimum = minimum;
    m_maximum = maximum > minimum ? maximum : minimum + 1;
    SetValue(m_value);
}

void Slider::SetValue(std::int32_t value) {
    m_value = value < m_minimum ? m_minimum : (value > m_maximum ? m_maximum : value);
}

void Slider::Draw(gfx::Canvas& canvas, const Theme& theme) {
    const bool horizontal = m_orientation == Orientation::Horizontal;
    const gfx::Rect<std::int32_t> track = horizontal
                                ? gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y + m_bounds.height / 2 - 3,
                                            m_bounds.width, 6}
                                : gfx::Rect<std::int32_t>{m_bounds.x + m_bounds.width / 2 - 3, m_bounds.y,
                                            6, m_bounds.height};
    canvas.FillRoundedRect(track, 3, theme.palette.track);
    const std::int32_t ratio = static_cast<std::int32_t>(
        (static_cast<std::int64_t>(m_value - m_minimum) * 1000) /
        (m_maximum - m_minimum));
    if (horizontal) {
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{track.x, track.y, track.width * ratio / 1000,
                                         track.height}, 3, theme.palette.accent);
        Circle(canvas, {track.x + track.width * ratio / 1000, track.y + 3},
               7, theme.palette.text, true);
    } else {
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{track.x, track.y + track.height * (1000 - ratio) / 1000,
                                         track.width, track.height * ratio / 1000},
                               3, theme.palette.accent);
        Circle(canvas, {track.x + 3,
                        track.y + track.height * (1000 - ratio) / 1000},
               7, theme.palette.text, true);
    }
}

bool Slider::OnEvent(const Event& event) {
    const bool horizontal = m_orientation == Orientation::Horizontal;
    const auto update = [&](gfx::Point<std::int32_t> point) {
        std::int32_t ratio = 0;
        if (horizontal) {
            ratio = (point.x - m_bounds.x) * 1000 /
                    (m_bounds.width > 0 ? m_bounds.width : 1);
        } else {
            ratio = 1000 - (point.y - m_bounds.y) * 1000 /
                               (m_bounds.height > 0 ? m_bounds.height : 1);
        }
        if (ratio < 0) ratio = 0;
        if (ratio > 1000) ratio = 1000;
        SetValue(m_minimum + (m_maximum - m_minimum) * ratio / 1000);
        if (m_step > 0) {
            m_value = m_minimum + ((m_value - m_minimum + m_step / 2) / m_step) * m_step;
        }
        if (m_callback != nullptr) m_callback(m_context, m_value);
        return true;
    };
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        m_dragging = true;
        return update(event.position);
    }
    if (event.type == EventType::MouseMove && m_dragging) {
        return update(event.position);
    }
    if (event.type == EventType::MouseUp) {
        m_dragging = false;
    }
    return false;
}

gfx::Size<std::int32_t> Slider::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 28};
}

} /* namespace aura::ui */
