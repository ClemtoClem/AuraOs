#include "ui/widgets/ring.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Ring::SetText(aura::kernel::lib::StringView title, aura::kernel::lib::StringView subtitle) {
    m_title.Assign(title);
    m_subtitle.Assign(subtitle);
}

void Ring::Draw(gfx::Canvas& canvas, const Theme& theme) {
    const std::int32_t radius = (m_bounds.width < m_bounds.height ? m_bounds.width
                                                                  : m_bounds.height) / 2 - 4;
    const gfx::Point<std::int32_t> center{m_bounds.x + m_bounds.width / 2, m_bounds.y + m_bounds.height / 2};
    Circle(canvas, center, radius, theme.palette.track, false);
    const gfx::Color color = m_has_color ? m_color : theme.palette.accent;
    static constexpr std::int32_t ARC_X[16] = {
        100, 92, 71, 38, 0, -38, -71, -92, -100, -92, -71, -38, 0, 38, 71, 92};
    static constexpr std::int32_t ARC_Y[16] = {
        0, 38, 71, 92, 100, 92, 71, 38, 0, -38, -71, -92, -100, -92, -71, -38};
    const std::int32_t steps = m_value * 16 / 1000;
    for (std::int32_t step = 1; step <= steps; ++step) {
        const std::int32_t point = (step + 12) & 15;
        Circle(canvas, {center.x + ARC_X[point] * radius / 100,
                        center.y + ARC_Y[point] * radius / 100},
               2, color, true);
    }
    TextIn(canvas, gfx::Rect<std::int32_t>{center.x - radius, center.y - 10, radius * 2, 20},
           m_title.View(), theme.palette.text, Alignment::Center, 2);
    TextIn(canvas, gfx::Rect<std::int32_t>{center.x - radius, center.y + 12, radius * 2, 18},
           m_subtitle.View(), theme.palette.text_dim, Alignment::Center);
}

} /* namespace aura::ui */
