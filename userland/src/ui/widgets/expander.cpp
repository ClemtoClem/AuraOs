#include "ui/widgets/expander.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Expander::Arrange(gfx::Rect<std::int32_t> bounds) {
    Widget::Arrange(bounds);
    const gfx::Rect<std::int32_t> content{bounds.x + 8, bounds.y + 30, bounds.width - 16,
                            bounds.height - 30};
    for (std::size_t index = 0; index < m_count; ++index) {
        m_children[index]->SetVisible(m_expanded);
        if (m_expanded) {
            m_children[index]->Arrange(gfx::Rect<std::int32_t>{content.x, content.y, content.width,
                                                 content.height / static_cast<std::int32_t>(m_count)});
        }
    }
}

void Expander::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, m_style.radius > 0 ? m_style.radius : 6,
                           theme.palette.surface);
    canvas.DrawRoundedRect(m_bounds, m_style.radius > 0 ? m_style.radius : 6,
                           theme.palette.border);
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + 12, m_bounds.y, m_bounds.width - 24, 30},
           m_title.View(), theme.palette.text);
    const std::int32_t y = m_bounds.y + 15;
    canvas.DrawLine({m_bounds.Right() - 22, y}, {m_bounds.Right() - 16,
                                                 m_expanded ? y + 5 : y - 5},
                    theme.palette.text_dim, 2);
    canvas.DrawLine({m_bounds.Right() - 13, y}, {m_bounds.Right() - 16,
                                                 m_expanded ? y + 5 : y - 5},
                    theme.palette.text_dim, 2);
    if (m_expanded) {
        Container::Draw(canvas, theme);
    }
}

bool Expander::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown &&
        gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, m_bounds.width, 30}.Contains(event.position)) {
        Toggle();
        NotifyChange();
        return true;
    }
    return m_expanded ? Container::OnEvent(event) : false;
}

} /* namespace aura::ui */
