#include "ui/widgets/navigator.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

bool Navigator::Push(Page& page) {
    if (m_depth >= MAX_PAGES) return false;
    m_pages[m_depth++] = &page;
    return true;
}

bool Navigator::Pop() {
    if (m_depth <= 1) return false;
    --m_depth;
    return true;
}

void Navigator::Arrange(gfx::Rect<std::int32_t> bounds) {
    Widget::Arrange(bounds);
    for (std::size_t index = 0; index < m_depth; ++index) {
        m_pages[index]->Arrange(bounds);
        m_pages[index]->SetVisible(index + 1 == m_depth);
    }
}

void Navigator::Draw(gfx::Canvas& canvas, const Theme& theme) {
    Page* page = Current();
    if (page != nullptr) page->Draw(canvas, theme);
}

bool Navigator::OnEvent(const Event& event) {
    Page* page = Current();
    return page != nullptr && page->OnEvent(event);
}

} /* namespace aura::ui */
