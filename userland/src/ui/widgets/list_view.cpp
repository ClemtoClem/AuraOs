#include "ui/widgets/list_view.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

bool ListView::AddItem(aura::kernel::lib::StringView text) {
    if (m_count >= MAX_ITEMS) {
        return false;
    }
    m_items[m_count++].Assign(text);
    return true;
}

void ListView::Clear() {
    m_count = 0;
    m_selected = 0;
    m_scroll = 0;
}

std::size_t ListView::VisibleRows() const {
    const std::int32_t height = m_bounds.height - 8;
    return height > 0 ? static_cast<std::size_t>(height / 22) : 1;
}

void ListView::EnsureSelectionVisible() {
    const std::size_t rows = VisibleRows();
    const std::int32_t selected = static_cast<std::int32_t>(m_selected);
    if (selected < m_scroll) {
        m_scroll = selected;
    } else if (selected >= m_scroll + static_cast<std::int32_t>(rows)) {
        m_scroll = selected - static_cast<std::int32_t>(rows) + 1;
    }
}

void ListView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }
    canvas.FillRoundedRect(m_bounds, theme.radius, theme.palette.surface);
    canvas.DrawRoundedRect(m_bounds, theme.radius, theme.palette.border);

    const std::size_t rows = VisibleRows();
    for (std::size_t row = 0; row < rows; ++row) {
        const auto index = static_cast<std::size_t>(m_scroll + static_cast<std::int32_t>(row));
        if (index >= m_count) {
            break;
        }
        const gfx::Rect<std::int32_t> line{m_bounds.x + 4, m_bounds.y + 4 + static_cast<std::int32_t>(row) * 22,
                             m_bounds.width - 8, 22};
        if (index == m_selected) {
            canvas.FillRoundedRect(line, 4, theme.palette.selection);
        }
        canvas.DrawTextClipped(line.Inset(6), line.x + 6, line.y + 3, m_items[index].View(),
                               index == m_selected ? theme.palette.text
                                                   : theme.palette.text_dim);
    }
}

bool ListView::OnEvent(const Event& event) {
    if (!m_visible || !m_enabled) {
        return false;
    }
    if (event.type == EventType::MouseDown &&
        (event.buttons & LEFT) != 0 && m_bounds.Contains(event.position)) {
        const std::int32_t relative = event.position.y - m_bounds.y - 4;
        if (relative >= 0) {
            const std::size_t row = static_cast<std::size_t>(relative / 22);
            const auto index = static_cast<std::size_t>(m_scroll + static_cast<std::int32_t>(row));
            if (index < m_count) {
                m_selected = index;
                EnsureSelectionVisible();
                if (m_callback != nullptr) {
                    m_callback(m_context, index, m_items[index].View());
                }
            }
        }
        SetFocus(true);
        return true;
    }
    if (event.type == EventType::Wheel && m_bounds.Contains(event.position)) {
        if (event.wheel > 0 && m_scroll > 0) {
            --m_scroll;
        } else if (event.wheel < 0 && m_scroll + static_cast<std::int32_t>(VisibleRows()) < static_cast<std::int32_t>(m_count)) {
            ++m_scroll;
        }
        return true;
    }
    if (event.type == EventType::KeyDown && m_focused) {
        if (event.key == static_cast<std::uint32_t>(Key::Down) && m_selected + 1 < m_count) {
            ++m_selected;
            EnsureSelectionVisible();
            return true;
        }
        if (event.key == static_cast<std::uint32_t>(Key::Up) && m_selected > 0) {
            --m_selected;
            EnsureSelectionVisible();
            return true;
        }
    }
    return false;
}

gfx::Size<std::int32_t> ListView::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

} /* namespace aura::ui */
