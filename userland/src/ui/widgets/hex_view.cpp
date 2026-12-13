#include "ui/widgets/hex_view.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void HexView::SetData(const void* data, std::size_t length) {
    if (length > MAX_BYTES) length = MAX_BYTES;
    m_length = length;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t index = 0; index < length; ++index) m_data[index] = bytes[index];
}

void HexView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    const std::int32_t row_height = 18;
    const auto rows = static_cast<std::size_t>(m_bounds.height / row_height);
    for (std::size_t row = 0; row < rows && row * 16 < m_length; ++row) {
        aura::kernel::lib::BasicText<96> text;
        text.AppendHex(m_base + row * 16, 8);
        text.Append("  ");
        for (std::size_t index = 0; index < 16 && row * 16 + index < m_length; ++index) {
            text.AppendHex(m_data[row * 16 + index], 2);
            text.Append(' ');
        }
        canvas.DrawText(m_bounds.x + 8, m_bounds.y + 4 + static_cast<std::int32_t>(row) * row_height,
                        text.View(), theme.palette.text);
    }
}

} /* namespace aura::ui */
