#include "ui/widgets/md_view.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void MdView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    TextView::Draw(canvas, theme);
    m_headings = 0;
    aura::kernel::lib::StringView text = m_text.View();
    std::size_t start = 0;
    while (start < text.Size()) {
        std::size_t end = start;
        while (end < text.Size() && text[end] != '\n') ++end;
        if (end > start && text[start] == '#') ++m_headings;
        start = end + 1;
    }
}

} /* namespace aura::ui */
