#include "ui/widgets/tab_bar.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

std::int32_t TabBar::AddTab(aura::kernel::lib::StringView text) {
    if (m_count >= MAX_TABS) return -1;
    const auto index = static_cast<std::int32_t>(m_count++);
    m_tabs[index].text.Assign(text);
    return index;
}

void TabBar::Clear() {
    m_count = 0;
    m_selected = 0;
}

void TabBar::SetSelected(std::int32_t index) {
    if (index >= 0 && index < static_cast<std::int32_t>(m_count)) m_selected = index;
}

void TabBar::SetText(std::int32_t index, aura::kernel::lib::StringView text) {
    if (index >= 0 && index < static_cast<std::int32_t>(m_count)) m_tabs[index].text.Assign(text);
}

void TabBar::SetModified(std::int32_t index, bool modified) {
    if (index >= 0 && index < static_cast<std::int32_t>(m_count)) m_tabs[index].modified = modified;
}

void TabBar::SetClosable(bool closable, CloseCallback callback, void* context) {
    m_closable = closable;
    m_close = callback;
    m_close_context = context;
}

void TabBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRect(m_bounds, theme.palette.surface);
    if (m_count == 0) return;
    const std::int32_t width = m_bounds.width / static_cast<std::int32_t>(m_count);
    for (std::size_t index = 0; index < m_count; ++index) {
        const gfx::Rect<std::int32_t> tab{m_bounds.x + static_cast<std::int32_t>(index) * width,
                            m_bounds.y, width, m_bounds.height};
        if (static_cast<std::int32_t>(index) == m_selected) {
            canvas.FillRect(tab, theme.palette.surface_alt);
            canvas.FillRect(gfx::Rect<std::int32_t>{tab.x, tab.Bottom() - 2, tab.width, 2},
                            theme.palette.accent);
        }
        TextIn(canvas, tab.Inset(8), m_tabs[index].text.View(), theme.palette.text);
        if (m_tabs[index].modified) {
            Circle(canvas, {tab.Right() - 14, tab.y + tab.height / 2}, 3,
                   theme.palette.warning, true);
        }
        if (m_closable) {
            canvas.DrawLine({tab.Right() - 18, tab.y + 10}, {tab.Right() - 10, tab.y + 18},
                            theme.palette.text_dim, 1);
            canvas.DrawLine({tab.Right() - 10, tab.y + 10}, {tab.Right() - 18, tab.y + 18},
                            theme.palette.text_dim, 1);
        }
    }
}

bool TabBar::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position) && m_count != 0) {
        const std::int32_t width = m_bounds.width / static_cast<std::int32_t>(m_count);
        const std::int32_t index = (event.position.x - m_bounds.x) / width;
        if (m_closable && event.position.x > m_bounds.x + (index + 1) * width - 24) {
            if (m_close != nullptr) m_close(m_close_context, index);
            return true;
        }
        SetSelected(index);
        NotifyChange();
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> TabBar::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 36};
}

} /* namespace aura::ui */
