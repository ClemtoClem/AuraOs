#include "ui/widgets/dialog.hpp"

#include "ui/widgets.hpp"
#include "draw.hpp"

namespace aura::ui {

using namespace detail;

void Dialog::Show(aura::kernel::lib::StringView title, aura::kernel::lib::StringView message) {
    m_title.Assign(title);
    m_message.Assign(message);
    m_open = true;
}

void Dialog::Close() {
    m_open = false;
}

void Dialog::SetButtons(const aura::kernel::lib::StringView* labels, std::size_t count) {
    if (count > 4) count = 4;
    m_button_count = count;
    for (std::size_t index = 0; index < count; ++index) m_buttons[index].Assign(labels[index]);
}

void Dialog::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_open) return;
    canvas.FillRectBlend(gfx::Rect<std::int32_t>{0, 0, canvas.Width(), canvas.Height()},
                         gfx::Color::Rgba(0, 0, 0, 130));
    const std::int32_t width = canvas.Width() / 2 > 360 ? canvas.Width() / 2 : 360;
    const std::int32_t height = 190;
    const gfx::Rect<std::int32_t> box{(canvas.Width() - width) / 2, (canvas.Height() - height) / 2,
                        width, height};
    canvas.FillRoundedRect(box, 10, theme.palette.surface);
    canvas.DrawRoundedRect(box, 10, theme.palette.border);
    TextIn(canvas, gfx::Rect<std::int32_t>{box.x + 16, box.y + 12, box.width - 32, 30}, m_title.View(),
           theme.palette.text, Alignment::Start, 2);
    canvas.DrawTextClipped(gfx::Rect<std::int32_t>{box.x + 16, box.y + 52, box.width - 32, 52},
                           box.x + 16, box.y + 52, m_message.View(), theme.palette.text_dim);
    std::int32_t x = box.Right() - 16 -
                     static_cast<std::int32_t>(m_button_count) * 100;
    for (std::size_t index = 0; index < m_button_count; ++index) {
        const gfx::Rect<std::int32_t> button{x, box.Bottom() - 44, 92, 30};
        canvas.FillRoundedRect(button, 6,
                               index + 1 == m_button_count ? theme.palette.accent
                                                           : theme.palette.surface_alt);
        TextIn(canvas, button, m_buttons[index].View(), theme.palette.text,
               Alignment::Center);
        x += 100;
    }
}

bool Dialog::OnEvent(const Event& event) {
    if (!m_open) return false;
    if (event.type == EventType::KeyDown &&
        event.key == static_cast<std::uint32_t>(Key::Escape)) {
        Close();
        if (m_callback != nullptr) m_callback(m_close_context, -1);
        return true;
    }
    if (event.type == EventType::MouseDown) {
        // Hors de la boite : fermeture.
        Close();
        if (m_callback != nullptr) m_callback(m_close_context, -1);
        return true;
    }
    return false;
}

} /* namespace aura::ui */
