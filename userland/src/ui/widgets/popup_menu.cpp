#include "ui/widgets/popup_menu.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void PopupMenu::Add(aura::kernel::lib::StringView text) {
    if (m_count >= MAX_ITEMS) return;
    m_items[m_count].separator = false;
    m_items[m_count].text.Assign(text);
    ++m_count;
}

void PopupMenu::AddSeparator() {
    if (m_count >= MAX_ITEMS) return;
    m_items[m_count].separator = true;
    m_items[m_count].text.Clear();
    ++m_count;
}

void PopupMenu::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_open) return;
    const gfx::Rect<std::int32_t> popup{m_position.x, m_position.y, 180,
                          static_cast<std::int32_t>(m_count) * 26 + 8};
    canvas.FillRectBlend(gfx::Rect<std::int32_t>{popup.x + 4, popup.y + 5, popup.width, popup.height},
                         theme.palette.shadow);
    canvas.FillRoundedRect(popup, 6, theme.palette.surface_alt);
    canvas.DrawRoundedRect(popup, 6, theme.palette.border);
    for (std::size_t index = 0; index < m_count; ++index) {
        const gfx::Rect<std::int32_t> row{popup.x + 4, popup.y + 4 + static_cast<std::int32_t>(index) * 26,
                            popup.width - 8, 26};
        if (m_items[index].separator) {
            canvas.FillRect(gfx::Rect<std::int32_t>{row.x + 6, row.y + 12, row.width - 12, 1},
                            theme.palette.border);
        } else {
            TextIn(canvas, row.Inset(6), m_items[index].text.View(), theme.palette.text);
        }
    }
}

bool PopupMenu::OnEvent(const Event& event) {
    if (!m_open) return false;
    if (event.type == EventType::MouseDown) {
        m_open = false;
        return true;
    }
    return false;
}

} /* namespace aura::ui */
