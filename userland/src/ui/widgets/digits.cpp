#include "ui/widgets/digits.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Digits::SetInt(std::int64_t value) {
    m_text.Clear();
    if (value < 0) {
        m_text.Append('-');
        value = -value;
    }
    char digits[24];
    std::size_t count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0 && count < sizeof(digits));
    while (count != 0) m_text.Append(digits[--count]);
}

void Digits::SetMilli(std::int32_t value) {
    SetInt(value / 1000);
    m_text.Append('.');
    std::int32_t fraction = value < 0 ? -value : value;
    fraction %= 1000;
    m_text.Append(static_cast<char>('0' + fraction / 100));
    m_text.Append(static_cast<char>('0' + (fraction / 10) % 10));
    m_text.Append(static_cast<char>('0' + fraction % 10));
}

void Digits::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    TextIn(canvas, m_bounds.Inset(6), m_text.Empty() ? m_format.View() : m_text.View(),
           theme.palette.text, Alignment::Center, 2);
}

gfx::Size<std::int32_t> Digits::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{120, 38};
}

} /* namespace aura::ui */
