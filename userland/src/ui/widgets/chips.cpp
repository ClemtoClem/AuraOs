#include "ui/widgets/chips.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

std::int32_t Chips::Add(aura::kernel::lib::StringView text) {
    if (m_count >= MAX_CHIPS) return -1;
    const auto index = static_cast<std::int32_t>(m_count++);
    m_chips[index].text.Assign(text);
    return index;
}

void Chips::Clear() {
    m_count = 0;
    m_selected = -1;
}

void Chips::SetSelected(std::int32_t index, bool selected) {
    if (index < 0 || index >= static_cast<std::int32_t>(m_count)) return;
    if (m_multi) {
        m_chips[index].selected = selected;
    } else if (selected) {
        for (std::size_t i = 0; i < m_count; ++i) m_chips[i].selected = false;
        m_chips[index].selected = true;
        m_selected = index;
    }
}

bool Chips::IsSelected(std::int32_t index) const {
    return index >= 0 && index < static_cast<std::int32_t>(m_count) && m_chips[index].selected;
}

void Chips::Draw(gfx::Canvas& canvas, const Theme& theme) {
    std::int32_t x = m_bounds.x + 4;
    const std::int32_t y = m_bounds.y + 4;
    for (std::size_t index = 0; index < m_count; ++index) {
        const std::int32_t width = gfx::Canvas::TextWidth(m_chips[index].text.View()) + 24;
        if (m_single_line && x + width > m_bounds.Right()) break;
        const gfx::Rect<std::int32_t> chip{x, y, width, m_bounds.height - 8};
        canvas.FillRoundedRect(chip, 12, m_chips[index].selected ? theme.palette.accent
                                                                 : theme.palette.surface_alt);
        TextIn(canvas, chip, m_chips[index].text.View(),
               m_chips[index].selected ? theme.palette.text : theme.palette.text_dim,
               Alignment::Center);
        x += width + 6;
        if (!m_single_line && x + width > m_bounds.Right()) {
            x = m_bounds.x + 4;
        }
    }
}

bool Chips::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        std::int32_t x = m_bounds.x + 4;
        for (std::size_t index = 0; index < m_count; ++index) {
            const std::int32_t width = gfx::Canvas::TextWidth(m_chips[index].text.View()) + 24;
            if (event.position.x >= x && event.position.x < x + width) {
                SetSelected(static_cast<std::int32_t>(index), !m_chips[index].selected);
                NotifyChange();
                return true;
            }
            x += width + 6;
        }
    }
    return false;
}

gfx::Size<std::int32_t> Chips::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 40};
}

} /* namespace aura::ui */
