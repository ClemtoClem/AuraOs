#include "ui/desktop.hpp"
#include "ui/icons.hpp"

namespace aura::ui {

namespace {

    using Rect = gfx::Rect<std::int32_t>;
    using Point = gfx::Point<std::int32_t>;

    constexpr gfx::Color CLOSE_HOT = gfx::Color::Rgb(0xC42B1C);
    constexpr gfx::Color CLOSE_PRESSED = gfx::Color::Rgb(0x9E2216);

    /// Retrait horizontal d'un coin arrondi a la ligne `row` (0 = bord).
    [[nodiscard]] std::int32_t CornerInset(std::int32_t radius, std::int32_t row) {
        const std::int32_t dy = radius - row;
        std::int32_t span = radius;
        while (span > 0 && span * span + dy * dy > radius * radius) {
            --span;
        }
        return radius - span;
    }

} /* namespace */

Window::Window() {
    m_focusable = true;
}

Window::Window(aura::kernel::lib::StringView title) : Window() {
    m_title.Assign(title);
}

Rect Window::TitleBounds() const {
    return Rect{m_bounds.x, m_bounds.y, m_bounds.width, TITLE_HEIGHT};
}

Rect Window::ContentBounds() const {
    return Rect{m_bounds.x + 1, m_bounds.y + TITLE_HEIGHT, m_bounds.width - 2,
                m_bounds.height - TITLE_HEIGHT - 1};
}

Rect Window::FrameBounds() const {
    if (!m_visible || m_minimized || m_bounds.Empty()) {
        return Rect{};
    }
    // L'ombre deborde du cadre et descend de quelques pixels.
    return Rect{m_bounds.x - SHADOW, m_bounds.y - SHADOW, m_bounds.width + SHADOW * 2,
                m_bounds.height + SHADOW * 2 + 8};
}

Rect Window::PartBounds(Part part) const {
    const Rect close{m_bounds.Right() - BUTTON_WIDTH, m_bounds.y, BUTTON_WIDTH, TITLE_HEIGHT};
    const Rect maximize = close.Offset(-BUTTON_WIDTH, 0);
    switch (part) {
    case Part::Close: return close;
    case Part::Maximize: return m_show_maximize ? maximize : Rect{};
    case Part::Minimize: return m_show_maximize ? maximize.Offset(-BUTTON_WIDTH, 0) : maximize;
    case Part::Caption: return TitleBounds();
    case Part::Client: return ContentBounds();
    default: return Rect{};
    }
}

Window::Part Window::HitTest(Point point, bool resizable) const {
    if (!m_visible || m_minimized || !m_bounds.Contains(point)) {
        return Part::None;
    }
    if (resizable) {
        const bool left = point.x < m_bounds.x + RESIZE_MARGIN;
        const bool right = point.x >= m_bounds.Right() - RESIZE_MARGIN;
        const bool top = point.y < m_bounds.y + 4;
        const bool bottom = point.y >= m_bounds.Bottom() - RESIZE_MARGIN;
        if (top && left) return Part::ResizeTopLeft;
        if (top && right) return Part::ResizeTopRight;
        if (bottom && left) return Part::ResizeBottomLeft;
        if (bottom && right) return Part::ResizeBottomRight;
        if (left) return Part::ResizeLeft;
        if (right) return Part::ResizeRight;
        if (top) return Part::ResizeTop;
        if (bottom) return Part::ResizeBottom;
    }
    if (point.y < m_bounds.y + TITLE_HEIGHT) {
        if (PartBounds(Part::Close).Contains(point)) return Part::Close;
        if (PartBounds(Part::Maximize).Contains(point)) return Part::Maximize;
        if (PartBounds(Part::Minimize).Contains(point)) return Part::Minimize;
        return Part::Caption;
    }
    return Part::Client;
}

void Window::RequestClose() {
    if (m_close_callback != nullptr) {
        m_close_callback(m_close_context, *this);
    }
}

void Window::SetFocus(bool focused) {
    Widget::SetFocus(focused);
    if (m_content != nullptr) {
        m_content->SetFocus(focused);
    }
}

void Window::MoveTo(Point position) {
    Arrange(Rect{position.x, position.y, m_bounds.width, m_bounds.height});
}

void Window::Arrange(Rect bounds) {
    Widget::Arrange(bounds);
    if (m_content != nullptr) {
        m_content->Arrange(ContentBounds());
    }
}

void Window::Maximize(Rect area) {
    if (!m_maximized && !m_snapped) {
        m_restore = m_bounds;
    }
    m_maximized = true;
    m_snapped = false;
    Arrange(area);
}

void Window::Snap(Rect area) {
    if (!m_maximized && !m_snapped) {
        m_restore = m_bounds;
    }
    m_snapped = true;
    m_maximized = false;
    Arrange(area);
}

void Window::Restore() {
    if (!m_maximized && !m_snapped) {
        return;
    }
    m_maximized = false;
    m_snapped = false;
    if (!m_restore.Empty()) {
        Arrange(m_restore);
    }
}

void Window::DrawCaption(gfx::Canvas& canvas, const Theme& theme) {
    const Rect title = TitleBounds();
    const gfx::Color ink = m_active ? theme.palette.text : theme.palette.text_dim;

    const Rect icon{title.x + 12, title.y + (TITLE_HEIGHT - 18) / 2, 18, 18};
    icons::DrawApp(canvas, icon, m_app_id.Empty() ? m_title.View() : m_app_id.View(), theme);

    const Rect minimize = PartBounds(Part::Minimize);
    const Rect text_area{icon.Right() + 10, title.y, minimize.x - icon.Right() - 18, TITLE_HEIGHT};
    canvas.DrawTextClipped(text_area, text_area.x,
                           title.y + (TITLE_HEIGHT - gfx::Canvas::LineHeight(1)) / 2,
                           m_title.View(), ink);

    const std::int32_t radius = (m_maximized || m_snapped) ? 0 : RADIUS;
    const Part parts[3] = {Part::Minimize, Part::Maximize, Part::Close};
    for (const Part part : parts) {
        const Rect button = PartBounds(part);
        if (button.Empty()) continue;
        const bool hot = m_hot == part;
        const bool pressed = m_pressed == part && hot;
        gfx::Color glyph = ink;
        if (hot || pressed) {
            gfx::Color fill = pressed ? theme.palette.selection : theme.palette.surface_hover;
            if (part == Part::Close) {
                fill = pressed ? CLOSE_PRESSED : CLOSE_HOT;
                glyph = gfx::Color::Rgb(0xFFFFFF);
            }
            if (part == Part::Close && radius > 0) {
                // Seul le coin superieur droit suit l'arrondi de la fenetre.
                canvas.FillRoundedRect(button, radius, fill);
                canvas.FillRect(Rect{button.x, button.y, button.width - radius, button.height}, fill);
                canvas.FillRect(Rect{button.x, button.y + radius, button.width, button.height - radius},
                                fill);
            } else {
                canvas.FillRect(button, fill);
            }
        }
        const std::int32_t cx = button.x + button.width / 2;
        const std::int32_t cy = button.y + button.height / 2;
        switch (part) {
        case Part::Minimize:
            canvas.FillRect(Rect{cx - 5, cy, 10, 1}, glyph);
            break;
        case Part::Maximize:
            if (m_maximized || m_snapped) {
                canvas.DrawRect(Rect{cx - 5, cy - 3, 8, 8}, glyph);
                canvas.FillRect(Rect{cx - 3, cy - 5, 8, 1}, glyph);
                canvas.FillRect(Rect{cx + 4, cy - 5, 1, 8}, glyph);
            } else {
                canvas.DrawRoundedRect(Rect{cx - 5, cy - 5, 10, 10}, 2, glyph);
            }
            break;
        case Part::Close:
            canvas.DrawLine({cx - 5, cy - 5}, {cx + 5, cy + 5}, glyph);
            canvas.DrawLine({cx + 5, cy - 5}, {cx - 5, cy + 5}, glyph);
            break;
        default:
            break;
        }
    }
}

void Window::DrawContent(gfx::Canvas& canvas, const Theme& theme) {
    const Rect content = ContentBounds();
    if (m_content == nullptr) {
        canvas.FillRect(content, theme.palette.background);
        return;
    }
    const std::int32_t radius = (m_maximized || m_snapped) ? 0 : RADIUS - 1;
    canvas.PushClip(Rect{content.x, content.y, content.width, content.height - radius});
    m_content->Draw(canvas, theme);
    canvas.PopClip();
    // Les deux coins bas suivent l'arrondi : une ligne de clip par rangee,
    // pour que la surface de l'application ne deborde pas du cadre.
    for (std::int32_t row = 0; row < radius; ++row) {
        const std::int32_t y = content.Bottom() - radius + row;
        const std::int32_t inset = CornerInset(radius, radius - row - 1);
        const Rect line{content.x + inset, y, content.width - inset * 2, 1};
        if (!Rect::Intersection(line, canvas.ClipRect()).Empty()) {
            canvas.PushClip(line);
            m_content->Draw(canvas, theme);
            canvas.PopClip();
        }
    }
}

void Window::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible || m_minimized) {
        return;
    }
    const bool square = m_maximized || m_snapped;
    const std::int32_t radius = square ? 0 : RADIUS;
    if (!m_maximized) {
        canvas.DrawShadow(m_bounds, radius, m_active ? SHADOW : (SHADOW * 2) / 3,
                          m_active ? 6 : 3, gfx::Color::Rgba(0, 0, 0, m_active ? 140 : 80));
    }
    canvas.FillRoundedRect(m_bounds, radius,
                           m_active ? theme.palette.surface : theme.palette.background_alt);
    DrawCaption(canvas, theme);
    if (!Rect::Intersection(ContentBounds(), canvas.ClipRect()).Empty()) {
        DrawContent(canvas, theme);
    }
    canvas.DrawRoundedRect(m_bounds, radius,
                           m_active ? theme.palette.accent.WithAlpha(150) : theme.palette.border);
}

bool Window::OnEvent(const Event& event) {
    if (!m_visible || m_minimized || m_content == nullptr) {
        return false;
    }
    return m_content->OnEvent(event);
}

} /* namespace aura::ui */
