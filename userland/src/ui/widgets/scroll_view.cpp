#include "ui/widgets/scroll_view.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void ScrollView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    PaintBackground(canvas, theme);
    for (std::size_t index = 0; index < m_count; ++index) {
        Widget* child = m_children[index];
        if (child == nullptr || !child->Visible()) continue;
        const gfx::Rect<std::int32_t> saved = child->Bounds();
        child->Arrange(gfx::Rect<std::int32_t>{saved.x, saved.y - m_scroll, saved.width, saved.height});
        child->Draw(canvas, theme);
        child->Arrange(saved);
    }
}

bool ScrollView::OnEvent(const Event& event) {
    if (event.type == EventType::Wheel && Bounds().Contains(event.position)) {
        m_scroll -= event.wheel * 24;
        if (m_scroll < 0) m_scroll = 0;
        return true;
    }
    Event shifted = event;
    if (event.type == EventType::MouseDown || event.type == EventType::MouseUp ||
        event.type == EventType::MouseMove) {
        shifted.position.y += m_scroll;
    }
    return Container::OnEvent(shifted);
}

} /* namespace aura::ui */
