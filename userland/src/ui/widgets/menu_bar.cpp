#include "ui/widgets/menu_bar.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

std::uint32_t MenuBar::AddMenu(aura::kernel::lib::StringView title) {
    if (m_count >= MAX_MENUS) return 0xFFFF;
    const auto index = static_cast<std::uint32_t>(m_count++);
    m_menus[index].title.Assign(title);
    return index;
}

std::uint32_t MenuBar::AddItem(std::uint32_t menu, aura::kernel::lib::StringView text,
                               Button::Callback callback, void* context) {
    if (menu >= m_count || m_menus[menu].count >= MAX_ITEMS) return 0xFFFF;
    const auto index = static_cast<std::uint32_t>(m_menus[menu].count++);
    m_menus[menu].items[index].text.Assign(text);
    m_menus[menu].items[index].callback = callback;
    m_menus[menu].items[index].context = context;
    return index;
}

void MenuBar::Clear() {
    m_count = 0;
    m_open = -1;
}

void MenuBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRect(m_bounds, theme.palette.surface);
    std::int32_t x = m_bounds.x + 8;
    for (std::size_t index = 0; index < m_count; ++index) {
        const gfx::Rect<std::int32_t> title{x, m_bounds.y, 96, m_bounds.height};
        if (static_cast<std::int32_t>(index) == m_open) {
            canvas.FillRect(gfx::Rect<std::int32_t>{title.x, title.y, title.width, title.height},
                            theme.palette.surface_hover);
        }
        TextIn(canvas, title.Inset(6), m_menus[index].title.View(), theme.palette.text);
        x += 96;
    }
    if (m_open >= 0 && static_cast<std::size_t>(m_open) < m_count) {
        const Menu& menu = m_menus[m_open];
        const gfx::Rect<std::int32_t> popup{m_bounds.x + 8 + m_open * 96, m_bounds.Bottom(),
                              180, static_cast<std::int32_t>(menu.count) * 24 + 8};
        canvas.FillRoundedRect(popup, 6, theme.palette.surface_alt);
        canvas.DrawRoundedRect(popup, 6, theme.palette.border);
        for (std::size_t item = 0; item < menu.count; ++item) {
            TextIn(canvas, gfx::Rect<std::int32_t>{popup.x + 10, popup.y + 4 + static_cast<std::int32_t>(item) * 24,
                                     popup.width - 20, 24},
                   menu.items[item].text.View(), theme.palette.text);
        }
    }
}

bool MenuBar::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown) {
        if (m_open >= 0 && static_cast<std::size_t>(m_open) < m_count) {
            const Menu& menu = m_menus[m_open];
            const gfx::Rect<std::int32_t> popup{m_bounds.x + 8 + m_open * 96, m_bounds.Bottom(), 180,
                                  static_cast<std::int32_t>(menu.count) * 24 + 8};
            if (popup.Contains(event.position)) {
                const std::int32_t item = (event.position.y - popup.y - 4) / 24;
                if (item >= 0 && item < static_cast<std::int32_t>(menu.count)) {
                    if (menu.items[item].callback != nullptr) {
                        menu.items[item].callback(menu.items[item].context);
                    }
                }
                m_open = -1;
                return true;
            }
        }
        if (Bounds().Contains(event.position)) {
            const std::int32_t index = (event.position.x - m_bounds.x - 8) / 96;
            if (index >= 0 && index < static_cast<std::int32_t>(m_count)) {
                m_open = (m_open == index) ? -1 : index;
                return true;
            }
        }
    }
    return false;
}

gfx::Size<std::int32_t> MenuBar::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{static_cast<std::int32_t>(m_count) * 96 + 16, 30};
}

} /* namespace aura::ui */
