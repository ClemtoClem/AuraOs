#include "ui/widgets/text_input.hpp"

#include "sys/abi.hpp"
#include "ui/widgets.hpp"

namespace aura::ui {

namespace {

    using aura::kernel::lib::String;
    using aura::kernel::lib::StringView;

    constexpr std::int32_t PADDING = 8;
    constexpr std::uint64_t DOUBLE_CLICK_MS = 400;

    [[nodiscard]] bool IsContinuation(char character) {
        return (static_cast<unsigned char>(character) & 0xC0u) == 0x80u;
    }

    [[nodiscard]] std::size_t Codepoints(StringView text, std::size_t end) {
        std::size_t count = 0;
        for (std::size_t index = 0; index < end && index < text.Size(); ++index) {
            if (!IsContinuation(text[index])) ++count;
        }
        return count;
    }

} /* namespace */

TextInput::TextInput() {
    m_focusable = true;
    m_buffer.SetMaxLength(191);
}

void TextInput::SetText(StringView text) {
    m_buffer.SetText(text);
    m_scroll = 0;
}

void TextInput::Clear() {
    m_buffer.Clear();
    m_scroll = 0;
}

void TextInput::Wipe() {
    m_buffer.Wipe();
    m_scroll = 0;
}

void TextInput::SetPassword(bool password) {
    if (m_password == password) return;
    m_password = password;
    if (!password) {
        m_buffer.SetSecret(false);
        return;
    }
    // Le texte deja present passe dans un tampon reserve d'un bloc ; l'ancien
    // tampon est efface plutot qu'abandonne au tas avec son contenu.
    aura::kernel::lib::BasicText<256> saved;
    saved.Assign(m_buffer.Text());
    m_buffer.Wipe();
    m_buffer.SetSecret(true);
    m_buffer.SetText(saved.View());
    volatile char* data = saved.Data();
    for (std::size_t index = 0; index < saved.CAPACITY; ++index) data[index] = 0;
}

void TextInput::BuildShown(String& shown) const {
    const StringView text = m_buffer.Text();
    if (!m_password) {
        shown = String{text};
        return;
    }
    // Un mot de passe n'est jamais dessine : une etoile par caractere.
    shown.Clear();
    for (std::size_t index = 0; index < text.Size(); ++index) {
        if (!IsContinuation(text[index])) shown.PushBack('*');
    }
}

std::size_t TextInput::ShownOffset(std::size_t offset) const {
    return m_password ? Codepoints(m_buffer.Text(), offset) : offset;
}

std::size_t TextInput::OffsetAt(std::int32_t x) const {
    // Police proportionnelle : on cherche la frontiere de caractere la plus
    // proche de `x` en mesurant les prefixes.
    String shown;
    BuildShown(shown);
    const StringView view = shown.View();
    const std::int32_t target = x - m_text_x;
    std::size_t best = 0;
    std::int32_t previous = 0;
    std::size_t index = 0;
    while (index < view.Size()) {
        std::size_t next = index + 1;
        while (next < view.Size() && IsContinuation(view[next])) ++next;
        const std::int32_t width = gfx::Canvas::TextWidth(view.Sub(0, next));
        if (target < (previous + width) / 2) break;
        best = next;
        previous = width;
        index = next;
    }
    if (!m_password) return best;
    // Etoile numero `best` -> octet du texte reel.
    const StringView text = m_buffer.Text();
    std::size_t count = 0;
    for (std::size_t offset = 0; offset < text.Size(); ++offset) {
        if (IsContinuation(text[offset])) continue;
        if (count == best) return offset;
        ++count;
    }
    return text.Size();
}

void TextInput::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }
    PaintBackground(canvas, theme);
    if (m_style.background.alpha == 0) {
        canvas.FillRoundedRect(m_bounds, theme.radius, theme.palette.surface);
    }
    canvas.DrawRoundedRect(m_bounds, theme.radius,
                           m_focused ? theme.palette.accent : theme.palette.border,
                           m_focused ? 2 : 1);

    // Marge horizontale seulement : un champ de 30 px laisserait sinon une
    // zone de 14 px, trop basse pour un glyphe de 16 px (texte invisible).
    const gfx::Rect<std::int32_t> inner{m_bounds.x + PADDING, m_bounds.y, m_bounds.width - 2 * PADDING,
                                        m_bounds.height};
    const std::int32_t line_height = gfx::Canvas::LineHeight(1);
    const std::int32_t y = m_bounds.y + (m_bounds.height - line_height) / 2;
    if (m_buffer.Empty() && !m_focused) {
        m_text_x = inner.x;
        canvas.DrawTextClipped(inner, inner.x, y, m_placeholder.View(), theme.palette.text_dim);
        return;
    }

    String shown;
    BuildShown(shown);
    const StringView view = shown.View();
    const std::int32_t cursor_width = gfx::Canvas::TextWidth(view.Sub(0, ShownOffset(m_buffer.Cursor())));

    // Defilement horizontal : le curseur reste dans la zone visible.
    if (cursor_width - m_scroll > inner.width - 2) m_scroll = cursor_width - inner.width + 2;
    if (cursor_width - m_scroll < 0) m_scroll = cursor_width;
    const std::int32_t total = gfx::Canvas::TextWidth(view);
    if (m_scroll > 0 && total - m_scroll < inner.width - 2) {
        m_scroll = total - inner.width + 2 > 0 ? total - inner.width + 2 : 0;
    }
    if (m_scroll < 0) m_scroll = 0;
    m_text_x = inner.x - m_scroll;

    if (m_buffer.HasSelection()) {
        const std::size_t start = ShownOffset(m_buffer.SelectionStart());
        const std::size_t end = ShownOffset(m_buffer.SelectionEnd());
        const std::int32_t from = m_text_x + gfx::Canvas::TextWidth(view.Sub(0, start));
        const std::int32_t to = m_text_x + gfx::Canvas::TextWidth(view.Sub(0, end));
        gfx::Rect<std::int32_t> selection{from, y, to - from, line_height};
        if (selection.x < inner.x) {
            selection.width -= inner.x - selection.x;
            selection.x = inner.x;
        }
        if (selection.Right() > inner.Right()) selection.width = inner.Right() - selection.x;
        if (selection.width > 0) {
            canvas.FillRect(selection, m_focused ? theme.palette.selection : theme.palette.surface_hover);
        }
    }
    canvas.DrawTextClipped(inner, m_text_x, y, view, theme.palette.text);

    if (m_focused) {
        const std::int32_t cursor_x = m_text_x + cursor_width;
        if (cursor_x >= inner.x - 1 && cursor_x <= inner.Right()) {
            canvas.FillRect(gfx::Rect<std::int32_t>{cursor_x, y, 1, line_height}, theme.palette.accent);
        }
    }
}

bool TextInput::OnEvent(const Event& event) {
    if (!m_visible || !m_enabled) {
        return false;
    }

    if (event.type == EventType::MouseDown) {
        if ((event.buttons & LEFT) == 0 || !m_bounds.Contains(event.position)) return false;
        SetFocus(true);
        const std::size_t offset = OffsetAt(event.position.x);
        const auto now = static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
        if (now - m_last_click_ms < DOUBLE_CLICK_MS && !m_password) {
            m_buffer.SelectWordAt(offset);
            m_last_click_ms = 0;
            return true;
        }
        m_last_click_ms = now;
        m_buffer.SetCursor(offset, event.shift);
        m_dragging = true;
        return true;
    }
    if (event.type == EventType::MouseMove) {
        if (!m_dragging) return false;
        m_buffer.SetCursor(OffsetAt(event.position.x), true);
        return true;
    }
    if (event.type == EventType::MouseUp) {
        const bool was = m_dragging;
        m_dragging = false;
        return was;
    }

    if (!m_focused) return false;

    if (event.type == EventType::KeyDown) {
        if (event.key == static_cast<std::uint32_t>(Key::Enter) ||
            event.key == static_cast<std::uint32_t>(Key::KP_Enter)) {
            if (m_callback != nullptr) m_callback(m_context, m_buffer.Text());
            return true;
        }
        if (event.key == static_cast<std::uint32_t>(Key::Escape)) {
            // Premier Echap : la selection ; second : le texte.
            if (m_buffer.HasSelection()) {
                m_buffer.ClearSelection();
            } else {
                Clear();
            }
            return true;
        }
        // Haut/Bas n'ont pas de sens sur une ligne : laisses a la navigation.
        if (event.key == static_cast<std::uint32_t>(Key::Up) ||
            event.key == static_cast<std::uint32_t>(Key::Down) ||
            event.key == static_cast<std::uint32_t>(Key::Tab)) {
            return false;
        }
    }
    return m_buffer.HandleEvent(event) != EditBuffer::Outcome::Ignored;
}

gfx::Size<std::int32_t> TextInput::Measure(gfx::Size<std::int32_t> available) const {
    const std::int32_t line = gfx::Canvas::LineHeight(1) + 12;
    return gfx::Size<std::int32_t>{available.width, line > 30 ? line : 30};
}

void TextInput::SetFocus(bool focused) {
    Widget::SetFocus(focused);
    if (!focused) m_dragging = false;
}

} /* namespace aura::ui */
