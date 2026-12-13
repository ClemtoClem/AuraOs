#include "ui/widgets/text_view.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void TextView::GotoLine(std::size_t line) {
    m_top_line = line;
}

void TextView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    const std::int32_t line_height = 16;
    const std::size_t visible = static_cast<std::size_t>(m_bounds.height / line_height);
    aura::kernel::lib::StringView text = m_text.View();
    aura::kernel::lib::BasicText<16> number_buffer;
    std::size_t line = 0;
    std::size_t start = 0;
    while (start <= text.Size() && line < m_top_line + visible) {
        std::size_t end = start;
        while (end < text.Size() && text[end] != '\n') ++end;
        if (line >= m_top_line) {
            const auto row = static_cast<std::int32_t>(line - m_top_line);
            const gfx::Rect<std::int32_t> area{m_bounds.x + 6, m_bounds.y + 4 + row * line_height,
                                 m_bounds.width - 12, line_height};
            if (m_line_numbers) {
                char number[16];
                std::size_t length = 0;
                std::size_t value = line + 1;
                do {
                    number[length++] = static_cast<char>('0' + value % 10);
                    value /= 10;
                } while (value != 0);
                while (length != 0) number_buffer.Append(number[--length]);
                canvas.DrawText(area.x, area.y, number_buffer.View(),
                                theme.palette.text_dim);
                number_buffer.Clear();
                canvas.DrawText(area.x + 32, area.y, text.Sub(start, end - start),
                                theme.palette.text);
            } else {
                canvas.DrawText(area.x, area.y, text.Sub(start, end - start),
                                theme.palette.text);
            }
        }
        start = end + 1;
        ++line;
    }
}

bool TextView::OnEvent(const Event& event) {
    if (event.type == EventType::Wheel && Bounds().Contains(event.position)) {
        if (event.wheel > 0 && m_top_line > 0) --m_top_line;
        if (event.wheel < 0) ++m_top_line;
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> TextView::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

} /* namespace aura::ui */
