#include "ui/widgets/path_bar.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void PathBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    std::int32_t x = m_bounds.x + 6;
    std::size_t start = 0;
    aura::kernel::lib::StringView path = m_path.View();
    while (start <= path.Size()) {
        std::size_t end = start;
        while (end < path.Size() && path[end] != '/') ++end;
        aura::kernel::lib::StringView segment = path.Sub(start, end - start);
        if (!segment.Empty()) {
            const std::int32_t width = gfx::Canvas::TextWidth(segment) + 12;
            TextIn(canvas, gfx::Rect<std::int32_t>{x, m_bounds.y, width, m_bounds.height}, segment,
                   theme.palette.text_dim);
            x += width + 6;
            TextIn(canvas, gfx::Rect<std::int32_t>{x - 4, m_bounds.y, 12, m_bounds.height}, "/",
                   theme.palette.text_dim);
        }
        start = end + 1;
    }
}

bool PathBar::OnEvent(const Event& event) {
    (void)event;
    return false;
}

gfx::Size<std::int32_t> PathBar::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 30};
}

} /* namespace aura::ui */
