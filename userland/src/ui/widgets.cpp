#include "ui/widgets.hpp"

namespace aura::ui {

// ============================================================================
// CONTENEUR
// ============================================================================

bool Container::Add(Widget& child) {
    if (m_count >= MAX_CHILDREN) {
        return false;
    }
    m_children[m_count++] = &child;
    return true;
}

void Container::ClearChildren() {
    for (std::size_t index = 0; index < m_count; ++index) {
        m_children[index] = nullptr;
    }
    m_count = 0;
}

void Container::Arrange(gfx::Rect<std::int32_t> bounds) {
    Widget::Arrange(bounds);
    ArrangeChildren(bounds.Inset(m_style.padding));
}

namespace {

    [[nodiscard]] std::int32_t ClampSize(std::int32_t value,
                                         std::int32_t minimum,
                                         std::int32_t maximum) {
        if (minimum > 0 && value < minimum) value = minimum;
        if (maximum > 0 && value > maximum) value = maximum;
        return value;
    }

} /* namespace */

void Container::ArrangeChildren(gfx::Rect<std::int32_t> content) {
    if (m_count == 0) {
        return;
    }
    const bool vertical = m_direction == Direction::Vertical;
    const std::int32_t count = static_cast<std::int32_t>(m_count);
    const std::int32_t gaps = m_style.gap * (count - 1);
    const std::int32_t axis = vertical ? content.height : content.width;

    std::int32_t slots[Container::MAX_CHILDREN]{};
    std::int32_t margins[Container::MAX_CHILDREN]{};
    bool any_flex = false;
    std::int32_t flex_total = 0;
    std::int32_t fixed_total = 0;
    std::int32_t margin_total = 0;

    for (std::size_t index = 0; index < m_count; ++index) {
        Widget& child = *m_children[index];
        const WidgetStyle& style = child.Style();
        const std::int32_t margin = style.margin;
        margins[index] = margin;
        margin_total += margin * 2;
        if (style.flex > 0) {
            any_flex = true;
            flex_total += style.flex;
            continue;
        }
        const gfx::Size<std::int32_t> measured = child.Measure(gfx::Size<std::int32_t>{
            vertical ? content.width - margin * 2 : content.width,
            vertical ? content.height : content.height - margin * 2});
        const std::int32_t natural = vertical ? measured.height : measured.width;
        slots[index] = ClampSize(natural, vertical ? style.min_height : style.min_width,
                                 vertical ? style.max_height : style.max_width);
        fixed_total += slots[index];
    }

    if (!any_flex) {
        // Comportement historique : partage egal, mais les marges sont
        // respectees et le dernier enfant absorbe les arrondis.
        const std::int32_t available = axis - gaps - margin_total;
        const std::int32_t each = available > 0 ? available / count : 0;
        std::int32_t cursor = 0;
        for (std::size_t index = 0; index < m_count; ++index) {
            const bool last = index + 1 == m_count;
            const std::int32_t length = last ? axis - cursor - margins[index] : each;
            const std::int32_t offset = cursor + margins[index];
            if (vertical) {
                m_children[index]->Arrange(gfx::Rect<std::int32_t>{
                    content.x + margins[index], content.y + offset,
                    content.width - margins[index] * 2,
                    length > 0 ? length : 0});
            } else {
                m_children[index]->Arrange(gfx::Rect<std::int32_t>{
                    content.x + offset, content.y + margins[index],
                    length > 0 ? length : 0,
                    content.height - margins[index] * 2});
            }
            cursor += each + margins[index] * 2 + m_style.gap;
        }
        return;
    }

    std::int32_t remaining = axis - gaps - margin_total - fixed_total;
    if (remaining < 0) remaining = 0;
    std::int32_t distributed = 0;
    std::int32_t flex_seen = 0;
    for (std::size_t index = 0; index < m_count; ++index) {
        const std::int32_t flex = m_children[index]->Style().flex;
        if (flex <= 0) continue;
        flex_seen += flex;
        std::int32_t share =
            flex_seen == flex_total ? remaining - distributed
                                    : (remaining * flex) / flex_total;
        if (share < 0) share = 0;
        slots[index] = share;
        distributed += share;
    }

    std::int32_t cursor = 0;
    for (std::size_t index = 0; index < m_count; ++index) {
        const std::int32_t margin = margins[index];
        const std::int32_t offset = cursor + margin;
        if (vertical) {
            m_children[index]->Arrange(gfx::Rect<std::int32_t>{
                content.x + margin, content.y + offset,
                content.width - margin * 2, slots[index]});
        } else {
            m_children[index]->Arrange(gfx::Rect<std::int32_t>{
                content.x + offset, content.y + margin, slots[index],
                content.height - margin * 2});
        }
        cursor += margin * 2 + slots[index] + m_style.gap;
    }
}

void Container::Draw(gfx::Canvas& canvas, const Theme& theme) {
    PaintBackground(canvas, theme);
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_children[index]->Visible()) {
            m_children[index]->Draw(canvas, theme);
        }
    }
}

bool Container::OnEvent(const Event& event) {
    // Les derniers ajoutes sont dessines au-dessus : ils recoivent l'evenement
    // en premier.
    for (std::size_t index = m_count; index != 0; --index) {
        Widget* child = m_children[index - 1];
        if (child->Visible() && child->OnEvent(event)) {
            return true;
        }
    }
    return false;
}

// ============================================================================
// LIBELLE
// ============================================================================

gfx::Color Label::ColorFor(const Theme& theme) const {
    switch (m_role) {
    case Role::Dim:
        return theme.palette.text_dim;
    case Role::Accent:
        return theme.palette.accent;
    case Role::Success:
        return theme.palette.success;
    case Role::Danger:
        return theme.palette.danger;
    case Role::Warning:
        return theme.palette.warning;
    case Role::Normal:
        break;
    }
    return theme.palette.text;
}

void Label::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }
    PaintBackground(canvas, theme);
    const std::int32_t width = gfx::Canvas::TextWidth(m_text.View(), m_scale);
    std::int32_t x = m_bounds.x;
    if (m_centered) {
        x += (m_bounds.width - width) / 2;
    }
    const std::int32_t y = m_bounds.y + (m_bounds.height - 16 * m_scale) / 2;
    canvas.DrawTextClipped(m_bounds, x, y, m_text.View(), ColorFor(theme), m_scale);
}

gfx::Size<std::int32_t> Label::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{gfx::Canvas::TextWidth(m_text.View(), m_scale),
                     16 * m_scale};
}

// ============================================================================
// BOUTON
// ============================================================================

void Button::Activate() {
    if (m_callback != nullptr && m_enabled) {
        m_callback(m_context);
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
        background = m_primary ? theme.palette.accent_hover
                               : theme.palette.surface_hover;
    }
    if (m_pressed) {
        background = m_primary ? theme.palette.accent_active
                               : theme.palette.selection;
    }
    if (!m_enabled) {
        background = theme.palette.surface;
    }

    canvas.FillRoundedRect(m_bounds, theme.radius, background);
    canvas.DrawRoundedRect(m_bounds, theme.radius, theme.palette.border);
    if (m_focused) {
        canvas.DrawRoundedRect(m_bounds.Inset(2), theme.radius > 3 ? theme.radius - 2 : 2,
                               theme.palette.accent);
    }

    const gfx::Color text = m_primary ? theme.palette.text : theme.palette.text;
    const std::int32_t width = gfx::Canvas::TextWidth(m_text.View());
    const std::int32_t x = m_bounds.x + (m_bounds.width - width) / 2;
    const std::int32_t y = m_bounds.y + (m_bounds.height - 16) / 2;
    canvas.DrawTextClipped(m_bounds.Inset(4), x, y, m_text.View(), text);
}

bool Button::OnEvent(const Event& event) {
    if (!m_visible || !m_enabled) {
        return false;
    }

    switch (event.type) {
    case EventType::MouseMove:
        m_hovered = m_bounds.Contains(event.position);
        return m_hovered;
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
            (event.key == static_cast<std::uint16_t>(Key::Enter) ||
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
    return gfx::Size<std::int32_t>{gfx::Canvas::TextWidth(m_text.View()) + 28, 30};
}

void Button::SetFocus(bool focused) {
    Widget::SetFocus(focused);
    if (!focused) {
        m_pressed = false;
    }
}

// ============================================================================
// SAISIE
// ============================================================================

void TextInput::SetText(core::StringView text) {
    m_text.Assign(text);
    m_cursor = m_text.Size();
}

void TextInput::Clear() {
    m_text.Clear();
    m_cursor = 0;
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

    const gfx::Rect<std::int32_t> inner = m_bounds.Inset(8);
    const std::int32_t y = m_bounds.y + (m_bounds.height - 16) / 2;
    if (m_text.Empty() && !m_focused) {
        canvas.DrawTextClipped(inner, inner.x, y, m_placeholder.View(),
                               theme.palette.text_dim);
        return;
    }

    canvas.DrawTextClipped(inner, inner.x, y, m_text.View(), theme.palette.text);

    if (m_focused) {
        const std::int32_t cursor_x = inner.x +
                                      static_cast<std::int32_t>(m_cursor) * 8;
        canvas.FillRect(gfx::Rect<std::int32_t>{cursor_x, y, 1, 16}, theme.palette.accent);
    }
}

bool TextInput::OnEvent(const Event& event) {
    if (!m_visible || !m_enabled) {
        return false;
    }

    if (event.type == EventType::MouseDown) {
        if ((event.buttons & LEFT) != 0 && m_bounds.Contains(event.position)) {
            SetFocus(true);
            return true;
        }
        return false;
    }

    if (event.type != EventType::KeyDown || !m_focused) {
        return false;
    }

    if (event.key == static_cast<std::uint16_t>(Key::Backspace)) {
        if (m_text.Size() != 0) {
            const std::size_t size = m_text.Size() - 1;
            m_text.Truncate(size);
            m_cursor = size;
        }
        return true;
    }
    if (event.key == static_cast<std::uint16_t>(Key::Enter)) {
        if (m_callback != nullptr) {
            m_callback(m_context, m_text.View());
        }
        return true;
    }
    if (event.key == static_cast<std::uint16_t>(Key::Escape)) {
        Clear();
        return true;
    }
    if (event.codepoint >= 0x20 && event.codepoint < 0x7F &&
        m_text.Size() + 1 < core::BasicText<192>::CAPACITY) {
        m_text.Append(static_cast<char>(event.codepoint));
        m_cursor = m_text.Size();
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> TextInput::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{available.width, 30};
}

void TextInput::SetFocus(bool focused) {
    Widget::SetFocus(focused);
}

// ============================================================================
// PROGRESSION
// ============================================================================

void ProgressBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }
    const std::int32_t radius = m_bounds.height / 2;
    canvas.FillRoundedRect(m_bounds, radius, theme.palette.surface_alt);
    const std::int32_t filled =
        (m_bounds.width * static_cast<std::int32_t>(m_value)) / 100;
    if (filled > 0) {
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, filled,
                                        m_bounds.height},
                               radius, theme.palette.accent);
    }
    canvas.DrawRoundedRect(m_bounds, radius, theme.palette.border);
}

gfx::Size<std::int32_t> ProgressBar::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{available.width, 10};
}

// ============================================================================
// LISTE
// ============================================================================

bool ListView::AddItem(core::StringView text) {
    if (m_count >= MAX_ITEMS) {
        return false;
    }
    m_items[m_count++].Assign(text);
    return true;
}

void ListView::Clear() {
    m_count = 0;
    m_selected = 0;
    m_scroll = 0;
}

std::size_t ListView::VisibleRows() const {
    const std::int32_t height = m_bounds.height - 8;
    return height > 0 ? static_cast<std::size_t>(height / 22) : 1;
}

void ListView::EnsureSelectionVisible() {
    const std::size_t rows = VisibleRows();
    const std::int32_t selected = static_cast<std::int32_t>(m_selected);
    if (selected < m_scroll) {
        m_scroll = selected;
    } else if (selected >= m_scroll + static_cast<std::int32_t>(rows)) {
        m_scroll = selected - static_cast<std::int32_t>(rows) + 1;
    }
}

void ListView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) {
        return;
    }
    canvas.FillRoundedRect(m_bounds, theme.radius, theme.palette.surface);
    canvas.DrawRoundedRect(m_bounds, theme.radius, theme.palette.border);

    const std::size_t rows = VisibleRows();
    for (std::size_t row = 0; row < rows; ++row) {
        const auto index = static_cast<std::size_t>(m_scroll + static_cast<std::int32_t>(row));
        if (index >= m_count) {
            break;
        }
        const gfx::Rect<std::int32_t> line{m_bounds.x + 4, m_bounds.y + 4 + static_cast<std::int32_t>(row) * 22,
                             m_bounds.width - 8, 22};
        if (index == m_selected) {
            canvas.FillRoundedRect(line, 4, theme.palette.selection);
        }
        canvas.DrawTextClipped(line.Inset(6), line.x + 6, line.y + 3, m_items[index].View(),
                               index == m_selected ? theme.palette.text
                                                   : theme.palette.text_dim);
    }
}

bool ListView::OnEvent(const Event& event) {
    if (!m_visible || !m_enabled) {
        return false;
    }
    if (event.type == EventType::MouseDown &&
        (event.buttons & LEFT) != 0 && m_bounds.Contains(event.position)) {
        const std::int32_t relative = event.position.y - m_bounds.y - 4;
        if (relative >= 0) {
            const std::size_t row = static_cast<std::size_t>(relative / 22);
            const auto index = static_cast<std::size_t>(m_scroll + static_cast<std::int32_t>(row));
            if (index < m_count) {
                m_selected = index;
                EnsureSelectionVisible();
                if (m_callback != nullptr) {
                    m_callback(m_context, index, m_items[index].View());
                }
            }
        }
        SetFocus(true);
        return true;
    }
    if (event.type == EventType::Wheel && m_bounds.Contains(event.position)) {
        if (event.wheel > 0 && m_scroll > 0) {
            --m_scroll;
        } else if (event.wheel < 0 && m_scroll + static_cast<std::int32_t>(VisibleRows()) < static_cast<std::int32_t>(m_count)) {
            ++m_scroll;
        }
        return true;
    }
    if (event.type == EventType::KeyDown && m_focused) {
        if (event.key == static_cast<std::uint16_t>(Key::Down) && m_selected + 1 < m_count) {
            ++m_selected;
            EnsureSelectionVisible();
            return true;
        }
        if (event.key == static_cast<std::uint16_t>(Key::Up) && m_selected > 0) {
            --m_selected;
            EnsureSelectionVisible();
            return true;
        }
    }
    return false;
}

gfx::Size<std::int32_t> ListView::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

gfx::Size<std::int32_t> Container::Measure(gfx::Size<std::int32_t> available) const {
    if (m_count == 0) {
        return gfx::Size<std::int32_t>{m_style.padding * 2, m_style.padding * 2};
    }
    const bool vertical = m_direction == Direction::Vertical;
    std::int32_t width = m_style.padding * 2;
    std::int32_t height = m_style.padding * 2;
    for (std::size_t index = 0; index < m_count; ++index) {
        const Widget& child = *m_children[index];
        const gfx::Size<std::int32_t> measured = child.Measure(available);
        const std::int32_t margin = child.Style().margin;
        if (vertical) {
            height += measured.height + margin * 2;
            const std::int32_t candidate =
                measured.width + margin * 2 + m_style.padding * 2;
            if (candidate > width) width = candidate;
        } else {
            width += measured.width + margin * 2;
            const std::int32_t candidate =
                measured.height + margin * 2 + m_style.padding * 2;
            if (candidate > height) height = candidate;
        }
    }
    if (vertical) {
        height += m_style.gap * static_cast<std::int32_t>(m_count - 1);
    } else {
        width += m_style.gap * static_cast<std::int32_t>(m_count - 1);
    }
    return gfx::Size<std::int32_t>{width, height};
}

} /* namespace aura::ui */
