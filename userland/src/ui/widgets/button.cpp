#include "ui/widgets/button.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void Button::Activate() {
    if (!m_enabled) return;
    if (m_callback != nullptr) {
        m_callback(m_context);
    } else {
        NotifyClick();
    }
}

void Button::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }

    gfx::Color background = m_primary ? theme.palette.accent : theme.palette.surface_alt;
    if (m_style.background.alpha != 0) {
        background = m_style.background;
    }
    if (m_hovered) {
        background = m_primary ? theme.palette.accent_hover : theme.palette.surface_hover;
    }
    if (m_pressed) {
        background = m_primary ? theme.palette.accent_active : theme.palette.selection;
    }
    if (!m_enabled) {
        background = theme.palette.surface;
    }

    const std::int32_t radius = m_style.radius > 0 ? m_style.radius : theme.radius - 2;
    const bool painted = !m_flat || m_hovered || m_pressed;
    if (painted) {
        canvas.FillRoundedRect(m_bounds, radius, background);
        if (!m_primary) {
            canvas.DrawRoundedRect(m_bounds, radius, theme.palette.border.WithAlpha(140));
        }
    }
    if (m_focused) {
        canvas.DrawRoundedRect(m_bounds.Inset(1), radius > 1 ? radius - 1 : 1,
                               theme.palette.accent);
    }

    const gfx::Color text = !m_enabled ? theme.palette.text_dim
                            : m_primary ? gfx::Color::Rgb(0xFFFFFF)
                            : ForegroundOr(theme.palette.text);
    const std::int32_t text_width = gfx::Canvas::TextWidth(m_text.View());
    const std::int32_t icon = m_glyph != Glyph::None ? 16 : 0;
    const std::int32_t gap = icon != 0 && text_width != 0 ? 8 : 0;
    const std::int32_t content = icon + gap + text_width;
    std::int32_t x = m_bounds.x + (m_bounds.width - content) / 2;
    if (x < m_bounds.x + 8 && icon != 0) x = m_bounds.x + 8;
    if (icon != 0) {
        icons::Draw(canvas, m_glyph,
                    gfx::Rect<std::int32_t>{x, m_bounds.y + (m_bounds.height - 16) / 2, 16, 16},
                    text);
        x += icon + gap;
    }
    if (text_width != 0) {
        canvas.DrawTextClipped(m_bounds.Inset(4), x,
                               m_bounds.y + (m_bounds.height - gfx::Canvas::LineHeight(1)) / 2,
                               m_text.View(), text);
    }
}

bool Button::OnEvent(const Event& event) {
    if (!m_visible || !m_enabled) {
        return false;
    }

    switch (event.type) {
    case EventType::MouseMove: {
        // Ne demander un redessin que si l'etat de survol change reellement.
        const bool hovered = m_bounds.Contains(event.position);
        const bool changed = hovered != m_hovered;
        m_hovered = hovered;
        return changed;
    }
    case EventType::MouseDown:
        if ((event.buttons & LEFT) != 0 && m_bounds.Contains(event.position)) {
            m_pressed = true;
            SetFocus(true);
            return true;
        }
        return false;
    case EventType::MouseUp:
        if (m_pressed) {
            m_pressed = false;
            if (m_bounds.Contains(event.position)) {
                Activate();
            }
            return true;
        }
        return false;
    case EventType::KeyDown:
        if (m_focused &&
            (event.key == static_cast<std::uint32_t>(Key::Enter) ||
             event.key == static_cast<std::uint16_t>(' '))) {
            Activate();
            return true;
        }
        return false;
    default:
        return false;
    }
}

gfx::Size<std::int32_t> Button::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    const std::int32_t text = gfx::Canvas::TextWidth(m_text.View());
    const std::int32_t icon = m_glyph != Glyph::None ? (text != 0 ? 24 : 16) : 0;
    // 32 px avec la police par defaut ; une police systeme plus haute agrandit
    // le bouton plutot que de rogner son libelle.
    const std::int32_t line = text != 0 ? gfx::Canvas::LineHeight(1) + 12 : 0;
    return gfx::Size<std::int32_t>{text + icon + (text != 0 ? 28 : 20), line > 32 ? line : 32};
}

void Button::SetFocus(bool focused) {
    Widget::SetFocus(focused);
    if (!focused) {
        m_pressed = false;
    }
}

} /* namespace aura::ui */
