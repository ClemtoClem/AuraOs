#include "ui/widgets/checkbox.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Checkbox::Draw(gfx::Canvas& canvas, const Theme& theme) {
    const std::int32_t size = 18;
    const gfx::Rect<std::int32_t> box{m_bounds.x, m_bounds.y + (m_bounds.height - size) / 2, size, size};
    canvas.FillRoundedRect(box, 4, m_checked ? theme.palette.accent : theme.palette.control);
    canvas.DrawRoundedRect(box, 4, theme.palette.border);
    if (m_checked) {
        canvas.DrawLine({box.x + 4, box.y + 9}, {box.x + 7, box.y + 13},
                        theme.palette.text, 2);
        canvas.DrawLine({box.x + 7, box.y + 13}, {box.x + 14, box.y + 5},
                        theme.palette.text, 2);
    }
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + 26, m_bounds.y, m_bounds.width - 26,
                             m_bounds.height},
           m_label.View(), theme.palette.text);
}

bool Checkbox::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        m_checked = !m_checked;
        NotifyChange();
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> Checkbox::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{120, 26};
}

} /* namespace aura::ui */
