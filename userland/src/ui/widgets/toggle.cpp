#include "ui/widgets/toggle.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Toggle::SetStates(const aura::kernel::lib::StringView* labels, std::size_t count) {
    if (count > 4) count = 4;
    m_count = count;
    for (std::size_t index = 0; index < count; ++index) {
        m_states[index].Assign(labels[index]);
    }
    if (m_index >= static_cast<std::int32_t>(m_count)) m_index = 0;
}

void Toggle::SetIndex(std::int32_t index) {
    if (m_count == 0) { m_index = 0; return; }
    if (index < 0) index = 0;
    if (index >= static_cast<std::int32_t>(m_count)) index = static_cast<std::int32_t>(m_count) - 1;
    m_index = index;
}

void Toggle::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 7, theme.palette.surface_alt);
    if (m_count != 0) {
        const std::int32_t width = m_bounds.width / static_cast<std::int32_t>(m_count);
        for (std::size_t index = 0; index < m_count; ++index) {
            const gfx::Rect<std::int32_t> cell{m_bounds.x + static_cast<std::int32_t>(index) * width,
                                 m_bounds.y, width, m_bounds.height};
            if (static_cast<std::int32_t>(index) == m_index) {
                canvas.FillRoundedRect(cell.Inset(3), 5, theme.palette.accent);
            }
            TextIn(canvas, cell, m_states[index].View(), theme.palette.text,
                   Alignment::Center);
        }
    }
}

bool Toggle::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position) &&
        m_count != 0) {
        const std::int32_t width = m_bounds.width / static_cast<std::int32_t>(m_count);
        const std::int32_t index = (event.position.x - m_bounds.x) / width;
        SetIndex(index);
        NotifyChange();
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> Toggle::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{180, 30};
}

} /* namespace aura::ui */
