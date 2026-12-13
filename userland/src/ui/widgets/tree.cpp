#include "ui/widgets/tree.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

// LISTES, ARBRES, MENUS

std::uint32_t Tree::AddItem(std::uint32_t parent, aura::kernel::lib::StringView text) {
    if (m_count >= MAX_ITEMS) return 0xFFFF;
    const auto index = static_cast<std::uint32_t>(m_count++);
    m_items[index].text.Assign(text);
    m_items[index].parent = parent == 0xFFFFFFFFu ? 0xFFFF : static_cast<std::uint16_t>(parent);
    m_items[index].depth = 0;
    if (m_items[index].parent != 0xFFFF) {
        m_items[index].depth = static_cast<std::uint8_t>(m_items[m_items[index].parent].depth + 1);
    }
    return index;
}

void Tree::Clear() {
    m_count = 0;
    m_selected = 0;
    m_scroll = 0;
}

aura::kernel::lib::StringView Tree::TextAt(std::size_t index) const {
    return index < m_count ? m_items[index].text.View() : aura::kernel::lib::StringView{};
}

void Tree::SetExpanded(std::size_t index, bool expanded) {
    if (index < m_count) m_items[index].expanded = expanded;
}

bool Tree::Expanded(std::size_t index) const {
    return index < m_count && m_items[index].expanded;
}

void Tree::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    std::int32_t y = m_bounds.y + 4 - m_scroll;
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_items[index].parent != 0xFFFF && !m_items[m_items[index].parent].expanded) {
            continue;
        }
        const gfx::Rect<std::int32_t> row{m_bounds.x + 4 + m_items[index].depth * 16, y,
                            m_bounds.width - 8 - m_items[index].depth * 16, 22};
        if (index == m_selected) {
            canvas.FillRoundedRect(row, 4, theme.palette.selection);
        }
        if (m_items[index].parent == 0xFFFF || m_items[index].expanded) {
            canvas.DrawLine({row.x + 4, row.y + 8}, {row.x + 10, row.y + 8},
                            theme.palette.text_dim, 1);
        }
        TextIn(canvas, row.Inset(4), m_items[index].text.View(), theme.palette.text);
        y += 22;
    }
}

bool Tree::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        const std::int32_t relative = event.position.y - m_bounds.y - 4 + m_scroll;
        if (relative >= 0) {
            const std::size_t index = static_cast<std::size_t>(relative / 22);
            if (index < m_count) {
                m_selected = index;
                if (m_items[index].parent == 0xFFFF) m_items[index].expanded = !m_items[index].expanded;
                return true;
            }
        }
    }
    if (event.type == EventType::Wheel && Bounds().Contains(event.position)) {
        m_scroll -= event.wheel * 20;
        if (m_scroll < 0) m_scroll = 0;
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> Tree::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

} /* namespace aura::ui */
