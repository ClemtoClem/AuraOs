#include "ui/widgets.hpp"

#include "sched/runtime.hpp"

namespace aura::ui {

namespace {

    void TextIn(gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds, core::StringView text,
                gfx::Color color, Alignment align = Alignment::Start,
                std::int32_t scale = 1) {
        if (text.Empty()) {
            return;
        }
        const std::int32_t width = gfx::Canvas::TextWidth(text, scale);
        std::int32_t x = bounds.x;
        if (align == Alignment::Center) {
            x = bounds.x + (bounds.width - width) / 2;
        } else if (align == Alignment::End) {
            x = bounds.Right() - width;
        }
        const std::int32_t height = 16 * scale;
        const std::int32_t y = bounds.y + (bounds.height - height) / 2;
        canvas.DrawTextClipped(bounds, x, y, text, color, scale);
    }

    [[nodiscard]] std::int32_t Isqrt(std::int32_t value) {
        std::int32_t result = 0;
        std::int32_t bit = 1 << 30;
        while (bit > value) bit >>= 2;
        std::int32_t remainder = value;
        while (bit != 0) {
            if (remainder >= result + bit) {
                remainder -= result + bit;
                result = (result >> 1) + bit;
            } else {
                result >>= 1;
            }
            bit >>= 2;
        }
        return result;
    }

    void Circle(gfx::Canvas& canvas, gfx::Point<std::int32_t> center, std::int32_t radius,
                gfx::Color color, bool filled) {
        if (radius <= 0) return;
        for (std::int32_t y = -radius; y <= radius; ++y) {
            const std::int32_t span = Isqrt(radius * radius - y * y);
            if (filled) {
                canvas.FillRect(gfx::Rect<std::int32_t>{center.x - span, center.y + y, span * 2 + 1, 1},
                                color);
            } else {
                canvas.SetPixel(center.x - span, center.y + y, color);
                canvas.SetPixel(center.x + span, center.y + y, color);
            }
        }
    }

    void DrawIcon(gfx::Canvas& canvas, IconButton::Icon icon, gfx::Rect<std::int32_t> box,
                  gfx::Color color) {
        const std::int32_t cx = box.x + box.width / 2;
        const std::int32_t cy = box.y + box.height / 2;
        const std::int32_t size = (box.width < box.height ? box.width : box.height) / 2;
        switch (icon) {
        case IconButton::Icon::Back:
            canvas.DrawLine({cx + size / 2, cy}, {cx - size / 2, cy}, color, 2);
            canvas.DrawLine({cx - size / 2, cy}, {cx, cy - size / 2}, color, 2);
            canvas.DrawLine({cx - size / 2, cy}, {cx, cy + size / 2}, color, 2);
            break;
        case IconButton::Icon::Close:
            canvas.DrawLine({cx - size / 2, cy - size / 2}, {cx + size / 2, cy + size / 2},
                            color, 2);
            canvas.DrawLine({cx + size / 2, cy - size / 2}, {cx - size / 2, cy + size / 2},
                            color, 2);
            break;
        case IconButton::Icon::Menu:
            for (std::int32_t index = -1; index <= 1; ++index) {
                canvas.FillRect(gfx::Rect<std::int32_t>{cx - size / 2, cy + index * 5, size, 2}, color);
            }
            break;
        case IconButton::Icon::More:
            for (std::int32_t index = -1; index <= 1; ++index) {
                Circle(canvas, {cx + index * 6, cy}, 2, color, true);
            }
            break;
        case IconButton::Icon::Plus:
            canvas.FillRect(gfx::Rect<std::int32_t>{cx - size / 2, cy - 1, size, 2}, color);
            canvas.FillRect(gfx::Rect<std::int32_t>{cx - 1, cy - size / 2, 2, size}, color);
            break;
        case IconButton::Icon::Minus:
            canvas.FillRect(gfx::Rect<std::int32_t>{cx - size / 2, cy - 1, size, 2}, color);
            break;
        case IconButton::Icon::Play:
            for (std::int32_t row = 0; row < size; ++row) {
                canvas.FillRect(gfx::Rect<std::int32_t>{cx - size / 2 + row / 2, cy - size / 2 + row,
                                          size - row, 1},
                                color);
                canvas.FillRect(gfx::Rect<std::int32_t>{cx - size / 2 + row / 2,
                                          cy + size / 2 - row, size - row, 1},
                                color);
            }
            break;
        case IconButton::Icon::Pause:
            canvas.FillRect(gfx::Rect<std::int32_t>{cx - size / 2, cy - size / 2, size / 3, size}, color);
            canvas.FillRect(gfx::Rect<std::int32_t>{cx + size / 4, cy - size / 2, size / 3, size}, color);
            break;
        case IconButton::Icon::Refresh:
            Circle(canvas, {cx, cy}, size / 2, color, false);
            canvas.DrawLine({cx + size / 2 - 2, cy - size / 3},
                            {cx + size / 2 + 3, cy - size / 3}, color, 2);
            canvas.DrawLine({cx + size / 2 + 3, cy - size / 3},
                            {cx + size / 2 + 3, cy + 2}, color, 2);
            break;
        case IconButton::Icon::Trash:
            canvas.DrawRect(gfx::Rect<std::int32_t>{cx - size / 2, cy - size / 3, size, size * 2 / 3},
                            color);
            canvas.DrawLine({cx - size / 2, cy - size / 2}, {cx + size / 2, cy - size / 2},
                            color, 2);
            break;
        case IconButton::Icon::Check:
            canvas.DrawLine({cx - size / 2, cy}, {cx - 2, cy + size / 3}, color, 2);
            canvas.DrawLine({cx - 2, cy + size / 3}, {cx + size / 2, cy - size / 2}, color, 2);
            break;
        case IconButton::Icon::Star:
            canvas.DrawLine({cx, cy - size / 2}, {cx, cy + size / 2}, color, 2);
            canvas.DrawLine({cx - size / 2, cy - size / 4}, {cx + size / 2, cy - size / 4},
                            color, 2);
            canvas.DrawLine({cx - size / 3, cy + size / 2}, {cx, cy - size / 4}, color, 2);
            canvas.DrawLine({cx + size / 3, cy + size / 2}, {cx, cy - size / 4}, color, 2);
            break;
        case IconButton::Icon::Theme:
            Circle(canvas, {cx, cy}, size / 2, color, false);
            canvas.FillRect(gfx::Rect<std::int32_t>{cx, cy - size / 2, size / 2, size}, color);
            break;
        case IconButton::Icon::Home:
            canvas.DrawLine({cx - size / 2, cy}, {cx, cy - size / 2}, color, 2);
            canvas.DrawLine({cx, cy - size / 2}, {cx + size / 2, cy}, color, 2);
            canvas.FillRect(gfx::Rect<std::int32_t>{cx - size / 3, cy, size * 2 / 3, size / 2}, color);
            break;
        case IconButton::Icon::Trophy:
            canvas.DrawRect(gfx::Rect<std::int32_t>{cx - size / 2, cy - size / 2, size, size / 2}, color);
            canvas.FillRect(gfx::Rect<std::int32_t>{cx - 2, cy, 4, size / 2}, color);
            break;
        case IconButton::Icon::Language:
            Circle(canvas, {cx, cy}, size / 2, color, false);
            canvas.DrawLine({cx - size / 2, cy}, {cx + size / 2, cy}, color, 1);
            canvas.DrawLine({cx, cy - size / 2}, {cx, cy + size / 2}, color, 1);
            break;
        case IconButton::Icon::None:
            break;
        }
    }

} /* namespace */

// ============================================================================
// CONTENEURS AVANCES
// ============================================================================

void ScrollView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    PaintBackground(canvas, theme);
    for (std::size_t index = 0; index < m_count; ++index) {
        Widget* child = m_children[index];
        if (child == nullptr || !child->Visible()) continue;
        const gfx::Rect<std::int32_t> saved = child->Bounds();
        child->Arrange(gfx::Rect<std::int32_t>{saved.x, saved.y - m_scroll, saved.width, saved.height});
        child->Draw(canvas, theme);
        child->Arrange(saved);
    }
}

bool ScrollView::OnEvent(const Event& event) {
    if (event.type == EventType::Wheel && Bounds().Contains(event.position)) {
        m_scroll -= event.wheel * 24;
        if (m_scroll < 0) m_scroll = 0;
        return true;
    }
    Event shifted = event;
    if (event.type == EventType::MouseDown || event.type == EventType::MouseUp ||
        event.type == EventType::MouseMove) {
        shifted.position.y += m_scroll;
    }
    return Container::OnEvent(shifted);
}

void Grid::SetColumns(std::int32_t min_width, std::int32_t max_columns) {
    m_min_column_width = min_width > 0 ? min_width : 1;
    m_max_columns = max_columns > 0 ? max_columns : 1;
}

void Grid::Arrange(gfx::Rect<std::int32_t> bounds) {
    Widget::Arrange(bounds);
    m_columns = 1;
    if (m_min_column_width > 0) {
        m_columns = bounds.width / m_min_column_width;
    }
    if (m_columns < 1) m_columns = 1;
    if (m_columns > m_max_columns) m_columns = m_max_columns;
    if (m_count == 0) return;
    const std::int32_t gap = m_style.gap;
    const std::int32_t columns = m_columns;
    const auto rows = static_cast<std::int32_t>((static_cast<std::int32_t>(m_count) + columns - 1) / columns);
    const std::int32_t cell_width = (bounds.width - gap * (columns - 1)) / columns;
    const std::int32_t cell_height = rows > 0 ? bounds.height / rows : bounds.height;
    for (std::size_t index = 0; index < m_count; ++index) {
        const auto column = static_cast<std::int32_t>(index) % columns;
        const auto row = static_cast<std::int32_t>(index) / columns;
        m_children[index]->Arrange(gfx::Rect<std::int32_t>{
            bounds.x + column * (cell_width + gap),
            bounds.y + row * (cell_height + gap),
            cell_width, cell_height - gap,
        });
    }
}

void Card::Draw(gfx::Canvas& canvas, const Theme& theme) {
    for (std::int32_t index = 1; index <= m_elevation; ++index) {
        canvas.FillRectBlend(gfx::Rect<std::int32_t>{m_bounds.x + index, m_bounds.y + index * 2,
                                       m_bounds.width, m_bounds.height},
                             theme.palette.shadow);
    }
    if (m_style.background.alpha == 0) {
        m_style.background = theme.palette.surface;
    }
    PaintBackground(canvas, theme);
    if (m_hovered) {
        canvas.FillRectBlend(m_bounds, theme.palette.surface_hover.WithAlpha(40));
    }
    Container::Draw(canvas, theme);
}

bool Card::OnEvent(const Event& event) {
    if (event.type == EventType::MouseMove) {
        m_hovered = Bounds().Contains(event.position);
        return m_hovered;
    }
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        SetFocus(true);
        return true;
    }
    if (event.type == EventType::MouseUp && Bounds().Contains(event.position)) {
        NotifyClick();
        return true;
    }
    return Container::OnEvent(event);
}

void Expander::Arrange(gfx::Rect<std::int32_t> bounds) {
    Widget::Arrange(bounds);
    const gfx::Rect<std::int32_t> content{bounds.x + 8, bounds.y + 30, bounds.width - 16,
                            bounds.height - 30};
    for (std::size_t index = 0; index < m_count; ++index) {
        m_children[index]->SetVisible(m_expanded);
        if (m_expanded) {
            m_children[index]->Arrange(gfx::Rect<std::int32_t>{content.x, content.y, content.width,
                                                 content.height / static_cast<std::int32_t>(m_count)});
        }
    }
}

void Expander::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, m_style.radius > 0 ? m_style.radius : 6,
                           theme.palette.surface);
    canvas.DrawRoundedRect(m_bounds, m_style.radius > 0 ? m_style.radius : 6,
                           theme.palette.border);
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + 12, m_bounds.y, m_bounds.width - 24, 30},
           m_title.View(), theme.palette.text);
    const std::int32_t y = m_bounds.y + 15;
    canvas.DrawLine({m_bounds.Right() - 22, y}, {m_bounds.Right() - 16,
                                                 m_expanded ? y + 5 : y - 5},
                    theme.palette.text_dim, 2);
    canvas.DrawLine({m_bounds.Right() - 13, y}, {m_bounds.Right() - 16,
                                                 m_expanded ? y + 5 : y - 5},
                    theme.palette.text_dim, 2);
    if (m_expanded) {
        Container::Draw(canvas, theme);
    }
}

bool Expander::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown &&
        gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, m_bounds.width, 30}.Contains(event.position)) {
        Toggle();
        NotifyChange();
        return true;
    }
    return m_expanded ? Container::OnEvent(event) : false;
}

// ============================================================================
// ACTIONS ET TEXTE AVANCES
// ============================================================================

void IconButton::Draw(gfx::Canvas& canvas, const Theme& theme) {
    const bool hovered = Hovered();
    const gfx::Color bg = hovered ? theme.palette.surface_hover : theme.palette.transparent;
    if (bg.alpha != 0) {
        Circle(canvas, {m_bounds.x + m_bounds.width / 2, m_bounds.y + m_bounds.height / 2},
               m_bounds.width / 2, bg, true);
    }
    DrawIcon(canvas, m_icon, m_bounds, m_style.foreground);
}

gfx::Size<std::int32_t> IconButton::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{34, 34};
}

void Icon::Draw(gfx::Canvas& canvas, const Theme& theme) {
    (void)theme;
    DrawIcon(canvas, m_glyph, m_bounds, m_has_color ? m_color : m_style.foreground);
}

gfx::Size<std::int32_t> Icon::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{24, 24};
}

void Checkbox::Draw(gfx::Canvas& canvas, const Theme& theme) {
    const std::int32_t size = 18;
    const gfx::Rect<std::int32_t> box{m_bounds.x, m_bounds.y + (m_bounds.height - size) / 2, size, size};
    canvas.FillRoundedRect(box, 4, m_checked ? theme.palette.accent : theme.palette.control);
    canvas.DrawRoundedRect(box, 4, theme.palette.border);
    if (m_checked) {
        canvas.DrawLine({box.x + 4, box.y + 9}, {box.x + 7, box.y + 13},
                        theme.palette.text, 2);
        canvas.DrawLine({box.x + 7, box.y + 13}, {box.x + 14, box.y + 5},
                        theme.palette.text, 2);
    }
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + 26, m_bounds.y, m_bounds.width - 26,
                             m_bounds.height},
           m_label.View(), theme.palette.text);
}

bool Checkbox::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        m_checked = !m_checked;
        NotifyChange();
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> Checkbox::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{120, 26};
}

void Switch::Draw(gfx::Canvas& canvas, const Theme& theme) {
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, m_bounds.width - 52, m_bounds.height},
           m_label.View(), theme.palette.text);
    const gfx::Rect<std::int32_t> track{m_bounds.Right() - 44, m_bounds.y + (m_bounds.height - 22) / 2,
                          44, 22};
    canvas.FillRoundedRect(track, 11, m_on ? theme.palette.accent : theme.palette.control);
    Circle(canvas, {m_on ? track.Right() - 11 : track.x + 11, track.y + 11}, 8,
           theme.palette.text, true);
}

bool Switch::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        m_on = !m_on;
        NotifyChange();
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> Switch::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{160, 28};
}

void Slider::SetRange(std::int32_t minimum, std::int32_t maximum) {
    m_minimum = minimum;
    m_maximum = maximum > minimum ? maximum : minimum + 1;
    SetValue(m_value);
}

void Slider::SetValue(std::int32_t value) {
    m_value = value < m_minimum ? m_minimum : (value > m_maximum ? m_maximum : value);
}

void Slider::Draw(gfx::Canvas& canvas, const Theme& theme) {
    const bool horizontal = m_orientation == Orientation::Horizontal;
    const gfx::Rect<std::int32_t> track = horizontal
                                ? gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y + m_bounds.height / 2 - 3,
                                            m_bounds.width, 6}
                                : gfx::Rect<std::int32_t>{m_bounds.x + m_bounds.width / 2 - 3, m_bounds.y,
                                            6, m_bounds.height};
    canvas.FillRoundedRect(track, 3, theme.palette.track);
    const std::int32_t ratio = static_cast<std::int32_t>(
        (static_cast<std::int64_t>(m_value - m_minimum) * 1000) /
        (m_maximum - m_minimum));
    if (horizontal) {
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{track.x, track.y, track.width * ratio / 1000,
                                         track.height}, 3, theme.palette.accent);
        Circle(canvas, {track.x + track.width * ratio / 1000, track.y + 3},
               7, theme.palette.text, true);
    } else {
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{track.x, track.y + track.height * (1000 - ratio) / 1000,
                                         track.width, track.height * ratio / 1000},
                               3, theme.palette.accent);
        Circle(canvas, {track.x + 3,
                        track.y + track.height * (1000 - ratio) / 1000},
               7, theme.palette.text, true);
    }
}

bool Slider::OnEvent(const Event& event) {
    const bool horizontal = m_orientation == Orientation::Horizontal;
    const auto update = [&](gfx::Point<std::int32_t> point) {
        std::int32_t ratio = 0;
        if (horizontal) {
            ratio = (point.x - m_bounds.x) * 1000 /
                    (m_bounds.width > 0 ? m_bounds.width : 1);
        } else {
            ratio = 1000 - (point.y - m_bounds.y) * 1000 /
                               (m_bounds.height > 0 ? m_bounds.height : 1);
        }
        if (ratio < 0) ratio = 0;
        if (ratio > 1000) ratio = 1000;
        SetValue(m_minimum + (m_maximum - m_minimum) * ratio / 1000);
        if (m_step > 0) {
            m_value = m_minimum + ((m_value - m_minimum + m_step / 2) / m_step) * m_step;
        }
        if (m_callback != nullptr) m_callback(m_context, m_value);
        return true;
    };
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        m_dragging = true;
        return update(event.position);
    }
    if (event.type == EventType::MouseMove && m_dragging) {
        return update(event.position);
    }
    if (event.type == EventType::MouseUp) {
        m_dragging = false;
    }
    return false;
}

gfx::Size<std::int32_t> Slider::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 28};
}

void Toggle::SetStates(const core::StringView* labels, std::size_t count) {
    if (count > 4) count = 4;
    m_count = count;
    for (std::size_t index = 0; index < count; ++index) {
        m_states[index].Assign(labels[index]);
    }
    if (m_index >= static_cast<std::int32_t>(m_count)) m_index = 0;
}

void Toggle::SetIndex(std::int32_t index) {
    if (m_count == 0) { m_index = 0; return; }
    if (index < 0) index = 0;
    if (index >= static_cast<std::int32_t>(m_count)) index = static_cast<std::int32_t>(m_count) - 1;
    m_index = index;
}

void Toggle::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 7, theme.palette.surface_alt);
    if (m_count != 0) {
        const std::int32_t width = m_bounds.width / static_cast<std::int32_t>(m_count);
        for (std::size_t index = 0; index < m_count; ++index) {
            const gfx::Rect<std::int32_t> cell{m_bounds.x + static_cast<std::int32_t>(index) * width,
                                 m_bounds.y, width, m_bounds.height};
            if (static_cast<std::int32_t>(index) == m_index) {
                canvas.FillRoundedRect(cell.Inset(3), 5, theme.palette.accent);
            }
            TextIn(canvas, cell, m_states[index].View(), theme.palette.text,
                   Alignment::Center);
        }
    }
}

bool Toggle::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position) &&
        m_count != 0) {
        const std::int32_t width = m_bounds.width / static_cast<std::int32_t>(m_count);
        const std::int32_t index = (event.position.x - m_bounds.x) / width;
        SetIndex(index);
        NotifyChange();
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> Toggle::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{180, 30};
}

void ScrollBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (m_orientation == Orientation::Vertical) {
        canvas.FillRoundedRect(m_bounds, 4, theme.palette.track);
        const std::int32_t height = m_bounds.height *
            (m_page_ratio < 50 ? 50 : m_page_ratio) / 1000;
        const std::int32_t travel = m_bounds.height - height;
        const std::int32_t y = m_bounds.y + travel * m_value / 1000;
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{m_bounds.x, y, m_bounds.width, height}, 4,
                               theme.palette.control_hover);
    } else {
        canvas.FillRoundedRect(m_bounds, 4, theme.palette.track);
        const std::int32_t width = m_bounds.width *
            (m_page_ratio < 50 ? 50 : m_page_ratio) / 1000;
        const std::int32_t travel = m_bounds.width - width;
        const std::int32_t x = m_bounds.x + travel * m_value / 1000;
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{x, m_bounds.y, width, m_bounds.height}, 4,
                               theme.palette.control_hover);
    }
}

bool ScrollBar::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        if (m_orientation == Orientation::Vertical) {
            m_value = (event.position.y - m_bounds.y) * 1000 /
                      (m_bounds.height > 0 ? m_bounds.height : 1);
        } else {
            m_value = (event.position.x - m_bounds.x) * 1000 /
                      (m_bounds.width > 0 ? m_bounds.width : 1);
        }
        if (m_value < 0) m_value = 0;
        if (m_value > 1000) m_value = 1000;
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> ScrollBar::Measure(gfx::Size<std::int32_t> available) const {
    return m_orientation == Orientation::Vertical ? gfx::Size<std::int32_t>{8, available.height}
                                                   : gfx::Size<std::int32_t>{available.width, 8};
}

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

// ============================================================================
// LISTES, ARBRES, MENUS
// ============================================================================

std::uint32_t Tree::AddItem(std::uint32_t parent, core::StringView text) {
    if (m_count >= MAX_ITEMS) return 0xFFFF;
    const auto index = static_cast<std::uint32_t>(m_count++);
    m_items[index].text.Assign(text);
    m_items[index].parent = parent == 0xFFFFFFFFu ? 0xFFFF : static_cast<std::uint16_t>(parent);
    m_items[index].depth = 0;
    if (m_items[index].parent != 0xFFFF) {
        m_items[index].depth = static_cast<std::uint8_t>(m_items[m_items[index].parent].depth + 1);
    }
    return index;
}

void Tree::Clear() {
    m_count = 0;
    m_selected = 0;
    m_scroll = 0;
}

core::StringView Tree::TextAt(std::size_t index) const {
    return index < m_count ? m_items[index].text.View() : core::StringView{};
}

void Tree::SetExpanded(std::size_t index, bool expanded) {
    if (index < m_count) m_items[index].expanded = expanded;
}

bool Tree::Expanded(std::size_t index) const {
    return index < m_count && m_items[index].expanded;
}

void Tree::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    std::int32_t y = m_bounds.y + 4 - m_scroll;
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_items[index].parent != 0xFFFF && !m_items[m_items[index].parent].expanded) {
            continue;
        }
        const gfx::Rect<std::int32_t> row{m_bounds.x + 4 + m_items[index].depth * 16, y,
                            m_bounds.width - 8 - m_items[index].depth * 16, 22};
        if (index == m_selected) {
            canvas.FillRoundedRect(row, 4, theme.palette.selection);
        }
        if (m_items[index].parent == 0xFFFF || m_items[index].expanded) {
            canvas.DrawLine({row.x + 4, row.y + 8}, {row.x + 10, row.y + 8},
                            theme.palette.text_dim, 1);
        }
        TextIn(canvas, row.Inset(4), m_items[index].text.View(), theme.palette.text);
        y += 22;
    }
}

bool Tree::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        const std::int32_t relative = event.position.y - m_bounds.y - 4 + m_scroll;
        if (relative >= 0) {
            const std::size_t index = static_cast<std::size_t>(relative / 22);
            if (index < m_count) {
                m_selected = index;
                if (m_items[index].parent == 0xFFFF) m_items[index].expanded = !m_items[index].expanded;
                return true;
            }
        }
    }
    if (event.type == EventType::Wheel && Bounds().Contains(event.position)) {
        m_scroll -= event.wheel * 20;
        if (m_scroll < 0) m_scroll = 0;
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> Tree::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

std::uint32_t MenuBar::AddMenu(core::StringView title) {
    if (m_count >= MAX_MENUS) return 0xFFFF;
    const auto index = static_cast<std::uint32_t>(m_count++);
    m_menus[index].title.Assign(title);
    return index;
}

std::uint32_t MenuBar::AddItem(std::uint32_t menu, core::StringView text,
                               Button::Callback callback, void* context) {
    if (menu >= m_count || m_menus[menu].count >= MAX_ITEMS) return 0xFFFF;
    const auto index = static_cast<std::uint32_t>(m_menus[menu].count++);
    m_menus[menu].items[index].text.Assign(text);
    m_menus[menu].items[index].callback = callback;
    m_menus[menu].items[index].context = context;
    return index;
}

void MenuBar::Clear() {
    m_count = 0;
    m_open = -1;
}

void MenuBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRect(m_bounds, theme.palette.surface);
    std::int32_t x = m_bounds.x + 8;
    for (std::size_t index = 0; index < m_count; ++index) {
        const gfx::Rect<std::int32_t> title{x, m_bounds.y, 96, m_bounds.height};
        if (static_cast<std::int32_t>(index) == m_open) {
            canvas.FillRect(gfx::Rect<std::int32_t>{title.x, title.y, title.width, title.height},
                            theme.palette.surface_hover);
        }
        TextIn(canvas, title.Inset(6), m_menus[index].title.View(), theme.palette.text);
        x += 96;
    }
    if (m_open >= 0 && static_cast<std::size_t>(m_open) < m_count) {
        const Menu& menu = m_menus[m_open];
        const gfx::Rect<std::int32_t> popup{m_bounds.x + 8 + m_open * 96, m_bounds.Bottom(),
                              180, static_cast<std::int32_t>(menu.count) * 24 + 8};
        canvas.FillRoundedRect(popup, 6, theme.palette.surface_alt);
        canvas.DrawRoundedRect(popup, 6, theme.palette.border);
        for (std::size_t item = 0; item < menu.count; ++item) {
            TextIn(canvas, gfx::Rect<std::int32_t>{popup.x + 10, popup.y + 4 + static_cast<std::int32_t>(item) * 24,
                                     popup.width - 20, 24},
                   menu.items[item].text.View(), theme.palette.text);
        }
    }
}

bool MenuBar::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown) {
        if (m_open >= 0 && static_cast<std::size_t>(m_open) < m_count) {
            const Menu& menu = m_menus[m_open];
            const gfx::Rect<std::int32_t> popup{m_bounds.x + 8 + m_open * 96, m_bounds.Bottom(), 180,
                                  static_cast<std::int32_t>(menu.count) * 24 + 8};
            if (popup.Contains(event.position)) {
                const std::int32_t item = (event.position.y - popup.y - 4) / 24;
                if (item >= 0 && item < static_cast<std::int32_t>(menu.count)) {
                    if (menu.items[item].callback != nullptr) {
                        menu.items[item].callback(menu.items[item].context);
                    }
                }
                m_open = -1;
                return true;
            }
        }
        if (Bounds().Contains(event.position)) {
            const std::int32_t index = (event.position.x - m_bounds.x - 8) / 96;
            if (index >= 0 && index < static_cast<std::int32_t>(m_count)) {
                m_open = (m_open == index) ? -1 : index;
                return true;
            }
        }
    }
    return false;
}

gfx::Size<std::int32_t> MenuBar::Measure(gfx::Size<std::int32_t> available) const {
    (void)available;
    return gfx::Size<std::int32_t>{static_cast<std::int32_t>(m_count) * 96 + 16, 30};
}

void WindowHeader::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRect(m_bounds, theme.palette.surface_alt);
    if (!m_icon.Empty()) {
        canvas.FillRoundedRect(gfx::Rect<std::int32_t>{m_bounds.x + 8, m_bounds.y + 7, 18, 18}, 4,
                               theme.palette.accent);
        TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + 8, m_bounds.y + 7, 18, 18}, m_icon.View(),
               theme.palette.text, Alignment::Center);
    }
    const std::int32_t title_x = m_bounds.x + (m_icon.Empty() ? 10 : 34);
    TextIn(canvas, gfx::Rect<std::int32_t>{title_x, m_bounds.y, m_bounds.width - title_x - 80,
                             m_bounds.height},
           m_title.View(), theme.palette.text, m_title_align);
    if (m_system_buttons) {
        for (std::int32_t index = 0; index < 3; ++index) {
            Circle(canvas, {m_bounds.Right() - 18 - index * 20, m_bounds.y + m_bounds.height / 2},
                   5, index == 0 ? theme.palette.danger : theme.palette.text_dim, true);
        }
    }
}

bool WindowHeader::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && m_system_buttons &&
        Bounds().Contains(event.position)) {
        const std::int32_t x = event.position.x;
        if (x >= m_bounds.Right() - 28 && m_close != nullptr) {
            m_close(m_close_context, *this);
            return true;
        }
        if (x >= m_bounds.Right() - 48 && m_maximize != nullptr) {
            m_maximize(m_maximize_context, *this);
            return true;
        }
        if (x >= m_bounds.Right() - 68 && m_minimize != nullptr) {
            m_minimize(m_minimize_context, *this);
            return true;
        }
    }
    return false;
}

gfx::Size<std::int32_t> WindowHeader::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 32};
}

void AppBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRect(m_bounds, theme.palette.surface_alt);
    if (m_back != BackMode::Never) {
        canvas.DrawLine({m_bounds.x + 16, m_bounds.y + m_bounds.height / 2},
                        {m_bounds.x + 28, m_bounds.y + m_bounds.height / 2 - 8},
                        theme.palette.text, 2);
        canvas.DrawLine({m_bounds.x + 16, m_bounds.y + m_bounds.height / 2},
                        {m_bounds.x + 28, m_bounds.y + m_bounds.height / 2 + 8},
                        theme.palette.text, 2);
    }
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + 40, m_bounds.y, m_bounds.width - 48,
                             m_bounds.height},
           m_title.View(), theme.palette.text);
}

bool AppBar::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position) &&
        event.position.x < m_bounds.x + 40 && m_back != BackMode::Never) {
        if (m_on_back != nullptr) m_on_back(m_back_context, *this);
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> AppBar::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 44};
}

std::int32_t TabBar::AddTab(core::StringView text) {
    if (m_count >= MAX_TABS) return -1;
    const auto index = static_cast<std::int32_t>(m_count++);
    m_tabs[index].text.Assign(text);
    return index;
}

void TabBar::Clear() {
    m_count = 0;
    m_selected = 0;
}

void TabBar::SetSelected(std::int32_t index) {
    if (index >= 0 && index < static_cast<std::int32_t>(m_count)) m_selected = index;
}

void TabBar::SetText(std::int32_t index, core::StringView text) {
    if (index >= 0 && index < static_cast<std::int32_t>(m_count)) m_tabs[index].text.Assign(text);
}

void TabBar::SetModified(std::int32_t index, bool modified) {
    if (index >= 0 && index < static_cast<std::int32_t>(m_count)) m_tabs[index].modified = modified;
}

void TabBar::SetClosable(bool closable, CloseCallback callback, void* context) {
    m_closable = closable;
    m_close = callback;
    m_close_context = context;
}

void TabBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRect(m_bounds, theme.palette.surface);
    if (m_count == 0) return;
    const std::int32_t width = m_bounds.width / static_cast<std::int32_t>(m_count);
    for (std::size_t index = 0; index < m_count; ++index) {
        const gfx::Rect<std::int32_t> tab{m_bounds.x + static_cast<std::int32_t>(index) * width,
                            m_bounds.y, width, m_bounds.height};
        if (static_cast<std::int32_t>(index) == m_selected) {
            canvas.FillRect(tab, theme.palette.surface_alt);
            canvas.FillRect(gfx::Rect<std::int32_t>{tab.x, tab.Bottom() - 2, tab.width, 2},
                            theme.palette.accent);
        }
        TextIn(canvas, tab.Inset(8), m_tabs[index].text.View(), theme.palette.text);
        if (m_tabs[index].modified) {
            Circle(canvas, {tab.Right() - 14, tab.y + tab.height / 2}, 3,
                   theme.palette.warning, true);
        }
        if (m_closable) {
            canvas.DrawLine({tab.Right() - 18, tab.y + 10}, {tab.Right() - 10, tab.y + 18},
                            theme.palette.text_dim, 1);
            canvas.DrawLine({tab.Right() - 10, tab.y + 10}, {tab.Right() - 18, tab.y + 18},
                            theme.palette.text_dim, 1);
        }
    }
}

bool TabBar::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position) && m_count != 0) {
        const std::int32_t width = m_bounds.width / static_cast<std::int32_t>(m_count);
        const std::int32_t index = (event.position.x - m_bounds.x) / width;
        if (m_closable && event.position.x > m_bounds.x + (index + 1) * width - 24) {
            if (m_close != nullptr) m_close(m_close_context, index);
            return true;
        }
        SetSelected(index);
        NotifyChange();
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> TabBar::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 36};
}

std::int32_t Chips::Add(core::StringView text) {
    if (m_count >= MAX_CHIPS) return -1;
    const auto index = static_cast<std::int32_t>(m_count++);
    m_chips[index].text.Assign(text);
    return index;
}

void Chips::Clear() {
    m_count = 0;
    m_selected = -1;
}

void Chips::SetSelected(std::int32_t index, bool selected) {
    if (index < 0 || index >= static_cast<std::int32_t>(m_count)) return;
    if (m_multi) {
        m_chips[index].selected = selected;
    } else if (selected) {
        for (std::size_t i = 0; i < m_count; ++i) m_chips[i].selected = false;
        m_chips[index].selected = true;
        m_selected = index;
    }
}

bool Chips::IsSelected(std::int32_t index) const {
    return index >= 0 && index < static_cast<std::int32_t>(m_count) && m_chips[index].selected;
}

void Chips::Draw(gfx::Canvas& canvas, const Theme& theme) {
    std::int32_t x = m_bounds.x + 4;
    const std::int32_t y = m_bounds.y + 4;
    for (std::size_t index = 0; index < m_count; ++index) {
        const std::int32_t width = gfx::Canvas::TextWidth(m_chips[index].text.View()) + 24;
        if (m_single_line && x + width > m_bounds.Right()) break;
        const gfx::Rect<std::int32_t> chip{x, y, width, m_bounds.height - 8};
        canvas.FillRoundedRect(chip, 12, m_chips[index].selected ? theme.palette.accent
                                                                 : theme.palette.surface_alt);
        TextIn(canvas, chip, m_chips[index].text.View(),
               m_chips[index].selected ? theme.palette.text : theme.palette.text_dim,
               Alignment::Center);
        x += width + 6;
        if (!m_single_line && x + width > m_bounds.Right()) {
            x = m_bounds.x + 4;
        }
    }
}

bool Chips::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position)) {
        std::int32_t x = m_bounds.x + 4;
        for (std::size_t index = 0; index < m_count; ++index) {
            const std::int32_t width = gfx::Canvas::TextWidth(m_chips[index].text.View()) + 24;
            if (event.position.x >= x && event.position.x < x + width) {
                SetSelected(static_cast<std::int32_t>(index), !m_chips[index].selected);
                NotifyChange();
                return true;
            }
            x += width + 6;
        }
    }
    return false;
}

gfx::Size<std::int32_t> Chips::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 40};
}

void PathBar::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    std::int32_t x = m_bounds.x + 6;
    std::size_t start = 0;
    core::StringView path = m_path.View();
    while (start <= path.Size()) {
        std::size_t end = start;
        while (end < path.Size() && path[end] != '/') ++end;
        core::StringView segment = path.Sub(start, end - start);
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

namespace aura::ui {

// ============================================================================
// TABLE, ITEMVIEW, MENUS CONTEXTUELS
// ============================================================================

void Table::SetColumns(const core::StringView* headers, std::size_t count) {
    if (count > MAX_COLUMNS) count = MAX_COLUMNS;
    m_columns = count;
    for (std::size_t index = 0; index < count; ++index) {
        m_headers[index].Assign(headers[index]);
    }
}

std::int32_t Table::AddRow(const core::StringView* cells, std::size_t count) {
    if (m_row_count >= MAX_ROWS) return -1;
    const auto row = static_cast<std::int32_t>(m_row_count++);
    if (count > m_columns) count = m_columns;
    for (std::size_t index = 0; index < count; ++index) {
        m_cells[row][index].Assign(cells[index]);
    }
    return row;
}

void Table::Clear() {
    m_row_count = 0;
    m_selected = -1;
}

void Table::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    if (m_columns == 0) return;
    const std::int32_t column_width = m_bounds.width / static_cast<std::int32_t>(m_columns);
    const std::int32_t header_height = 28;
    canvas.FillRect(gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, m_bounds.width, header_height},
                    theme.palette.surface_alt);
    for (std::size_t column = 0; column < m_columns; ++column) {
        TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + static_cast<std::int32_t>(column) * column_width,
                                 m_bounds.y, column_width, header_height},
               m_headers[column].View(), theme.palette.text_dim);
    }
    for (std::size_t row = 0; row < m_row_count; ++row) {
        const gfx::Rect<std::int32_t> line{m_bounds.x, m_bounds.y + header_height +
                                 static_cast<std::int32_t>(row) * 24,
                             m_bounds.width, 24};
        if (static_cast<std::int32_t>(row) == m_selected) {
            canvas.FillRect(line, theme.palette.selection);
        }
        for (std::size_t column = 0; column < m_columns; ++column) {
            TextIn(canvas, gfx::Rect<std::int32_t>{line.x + static_cast<std::int32_t>(column) * column_width + 6,
                                     line.y, column_width - 8, line.height},
                   m_cells[row][column].View(), theme.palette.text);
        }
    }
}

bool Table::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position) &&
        m_selectable) {
        const std::int32_t row = (event.position.y - m_bounds.y - 28) / 24;
        if (row >= 0 && row < static_cast<std::int32_t>(m_row_count)) {
            m_selected = row;
            NotifyChange();
            return true;
        }
    }
    return false;
}

gfx::Size<std::int32_t> Table::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, 28 + static_cast<std::int32_t>(m_row_count) * 24};
}

void ItemView::SetSelected(std::size_t index, bool selected) {
    if (index >= m_count) return;
    if (selected) {
        m_selected = index;
    } else if (m_selected == index) {
        m_selected = 0;
    }
}

void ItemView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    if (m_count == 0) {
        TextIn(canvas, m_bounds, "Aucun element", theme.palette.text_dim,
               Alignment::Center);
        return;
    }
    if (m_mode == ItemViewMode::List) {
        const std::int32_t row_height = 32;
        const std::size_t visible = static_cast<std::size_t>(m_bounds.height / row_height);
        const std::size_t start = m_scroll > 0
                                      ? static_cast<std::size_t>(m_scroll / row_height)
                                      : 0;
        for (std::size_t row = 0; row < visible && start + row < m_count; ++row) {
            const std::size_t index = start + row;
            const gfx::Rect<std::int32_t> line{m_bounds.x + 4, m_bounds.y + 4 +
                                     static_cast<std::int32_t>(row) * row_height,
                                 m_bounds.width - 8, row_height};
            if (index == m_selected) {
                canvas.FillRoundedRect(line, 4, theme.palette.selection);
            }
            core::BasicText<96> title;
            core::BasicText<64> subtitle;
            if (m_source != nullptr) m_source(m_source_context, index, title, subtitle);
            TextIn(canvas, line.Inset(6), title.View(), theme.palette.text);
        }
    } else {
        const std::int32_t tile = 104;
        const std::int32_t columns = m_bounds.width / tile > 0 ? m_bounds.width / tile : 1;
        for (std::size_t index = 0; index < m_count; ++index) {
            const auto column = static_cast<std::int32_t>(index) % columns;
            const auto row = static_cast<std::int32_t>(index) / columns;
            const gfx::Rect<std::int32_t> cell{m_bounds.x + column * tile + 4,
                                 m_bounds.y + row * tile + 4, tile - 8, tile - 8};
            if (index == m_selected) {
                canvas.FillRoundedRect(cell, 6, theme.palette.selection);
            }
            core::BasicText<96> title;
            core::BasicText<64> subtitle;
            if (m_source != nullptr) m_source(m_source_context, index, title, subtitle);
            canvas.FillRoundedRect(gfx::Rect<std::int32_t>{cell.x + cell.width / 4, cell.y + 10,
                                             cell.width / 2, cell.height / 2},
                                   6, theme.palette.surface_alt);
            TextIn(canvas, gfx::Rect<std::int32_t>{cell.x, cell.Bottom() - 22, cell.width, 22},
                   title.View(), theme.palette.text, Alignment::Center);
        }
    }
}

bool ItemView::OnEvent(const Event& event) {
    if (event.type == EventType::MouseDown && Bounds().Contains(event.position) &&
        m_count != 0) {
        const std::int32_t row_height = m_mode == ItemViewMode::List ? 32 : 104;
        if (m_mode == ItemViewMode::List) {
            const std::size_t index = static_cast<std::size_t>(
                (event.position.y - m_bounds.y + m_scroll) / row_height);
            if (index < m_count) {
                m_selected = index;
                NotifyChange();
                return true;
            }
        } else {
            const std::int32_t tile = 104;
            const std::int32_t columns = m_bounds.width / tile > 0 ? m_bounds.width / tile : 1;
            const std::int32_t column = (event.position.x - m_bounds.x) / tile;
            const std::int32_t row = (event.position.y - m_bounds.y) / tile;
            const std::size_t index = static_cast<std::size_t>(row * columns + column);
            if (index < m_count) {
                m_selected = index;
                NotifyChange();
                return true;
            }
        }
    }
    if (event.type == EventType::Wheel && Bounds().Contains(event.position)) {
        m_scroll -= event.wheel * 24;
        if (m_scroll < 0) m_scroll = 0;
        return true;
    }
    return false;
}

gfx::Size<std::int32_t> ItemView::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

void PopupMenu::Add(core::StringView text) {
    if (m_count >= MAX_ITEMS) return;
    m_items[m_count].separator = false;
    m_items[m_count].text.Assign(text);
    ++m_count;
}

void PopupMenu::AddSeparator() {
    if (m_count >= MAX_ITEMS) return;
    m_items[m_count].separator = true;
    m_items[m_count].text.Clear();
    ++m_count;
}

void PopupMenu::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_open) return;
    const gfx::Rect<std::int32_t> popup{m_position.x, m_position.y, 180,
                          static_cast<std::int32_t>(m_count) * 26 + 8};
    canvas.FillRectBlend(gfx::Rect<std::int32_t>{popup.x + 4, popup.y + 5, popup.width, popup.height},
                         theme.palette.shadow);
    canvas.FillRoundedRect(popup, 6, theme.palette.surface_alt);
    canvas.DrawRoundedRect(popup, 6, theme.palette.border);
    for (std::size_t index = 0; index < m_count; ++index) {
        const gfx::Rect<std::int32_t> row{popup.x + 4, popup.y + 4 + static_cast<std::int32_t>(index) * 26,
                            popup.width - 8, 26};
        if (m_items[index].separator) {
            canvas.FillRect(gfx::Rect<std::int32_t>{row.x + 6, row.y + 12, row.width - 12, 1},
                            theme.palette.border);
        } else {
            TextIn(canvas, row.Inset(6), m_items[index].text.View(), theme.palette.text);
        }
    }
}

bool PopupMenu::OnEvent(const Event& event) {
    if (!m_open) return false;
    if (event.type == EventType::MouseDown) {
        m_open = false;
        return true;
    }
    return false;
}

// ============================================================================
// SURCOUCHES ET MEDIAS
// ============================================================================

void Dialog::Show(core::StringView title, core::StringView message) {
    m_title.Assign(title);
    m_message.Assign(message);
    m_open = true;
}

void Dialog::Close() {
    m_open = false;
}

void Dialog::SetButtons(const core::StringView* labels, std::size_t count) {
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
        event.key == static_cast<std::uint16_t>(Key::Escape)) {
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

void Toast::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible_toast) return;
    const std::int32_t width = gfx::Canvas::TextWidth(m_text.View()) + 32;
    const gfx::Rect<std::int32_t> box{canvas.Width() / 2 - width / 2, canvas.Height() - 80,
                        width, 34};
    canvas.FillRoundedRect(box, 8, theme.palette.surface_alt);
    TextIn(canvas, box, m_text.View(), theme.palette.text, Alignment::Center);
}

void MiniPlayer::SetMedia(core::StringView title, core::StringView subtitle,
                          bool playing) {
    m_title.Assign(title);
    m_subtitle.Assign(subtitle);
    m_playing = playing;
}

void MiniPlayer::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible_player) return;
    const gfx::Rect<std::int32_t> box{canvas.Width() - 330, canvas.Height() - 126, 300, 76};
    canvas.FillRectBlend(gfx::Rect<std::int32_t>{box.x + 3, box.y + 4, box.width, box.height},
                         theme.palette.shadow);
    canvas.FillRoundedRect(box, 10, theme.palette.surface_alt);
    canvas.DrawRoundedRect(box, 10, theme.palette.border);
    Circle(canvas, {box.x + 34, box.y + 32}, 18, theme.palette.accent, true);
    DrawIcon(canvas, m_playing ? IconButton::Icon::Pause : IconButton::Icon::Play,
             gfx::Rect<std::int32_t>{box.x + 22, box.y + 20, 24, 24}, theme.palette.text);
    TextIn(canvas, gfx::Rect<std::int32_t>{box.x + 62, box.y + 8, box.width - 78, 24}, m_title.View(),
           theme.palette.text);
    TextIn(canvas, gfx::Rect<std::int32_t>{box.x + 62, box.y + 30, box.width - 78, 20},
           m_subtitle.View(), theme.palette.text_dim);
    canvas.FillRoundedRect(gfx::Rect<std::int32_t>{box.x + 62, box.y + 56, box.width - 78, 4}, 2,
                           theme.palette.track);
    canvas.FillRoundedRect(gfx::Rect<std::int32_t>{box.x + 62, box.y + 56,
                                     (box.width - 78) * m_progress / 1000,
                                     4}, 2, theme.palette.accent);
}

void Ring::SetText(core::StringView title, core::StringView subtitle) {
    m_title.Assign(title);
    m_subtitle.Assign(subtitle);
}

void Ring::Draw(gfx::Canvas& canvas, const Theme& theme) {
    const std::int32_t radius = (m_bounds.width < m_bounds.height ? m_bounds.width
                                                                  : m_bounds.height) / 2 - 4;
    const gfx::Point<std::int32_t> center{m_bounds.x + m_bounds.width / 2, m_bounds.y + m_bounds.height / 2};
    Circle(canvas, center, radius, theme.palette.track, false);
    const gfx::Color color = m_has_color ? m_color : theme.palette.accent;
    static constexpr std::int32_t ARC_X[16] = {
        100, 92, 71, 38, 0, -38, -71, -92, -100, -92, -71, -38, 0, 38, 71, 92};
    static constexpr std::int32_t ARC_Y[16] = {
        0, 38, 71, 92, 100, 92, 71, 38, 0, -38, -71, -92, -100, -92, -71, -38};
    const std::int32_t steps = m_value * 16 / 1000;
    for (std::int32_t step = 1; step <= steps; ++step) {
        const std::int32_t point = (step + 12) & 15;
        Circle(canvas, {center.x + ARC_X[point] * radius / 100,
                        center.y + ARC_Y[point] * radius / 100},
               2, color, true);
    }
    TextIn(canvas, gfx::Rect<std::int32_t>{center.x - radius, center.y - 10, radius * 2, 20},
           m_title.View(), theme.palette.text, Alignment::Center, 2);
    TextIn(canvas, gfx::Rect<std::int32_t>{center.x - radius, center.y + 12, radius * 2, 18},
           m_subtitle.View(), theme.palette.text_dim, Alignment::Center);
}

void CanvasWidget::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (m_draw != nullptr) {
        m_draw(canvas, m_bounds, theme, m_context);
    } else {
        canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface_alt);
    }
}

bool CanvasWidget::OnEvent(const Event& event) {
    return m_event != nullptr ? m_event(event, m_context) : false;
}

// ============================================================================
// TEXTE, DOCUMENTS, IMAGES
// ============================================================================

void CanvasView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    if (!m_visible) return;
    PaintBackground(canvas, theme);
    canvas.PushClip(m_bounds);
    if (m_draw != nullptr) {
        m_draw(m_draw_context, canvas, m_bounds, theme);
    }
    canvas.PopClip();
}

void SurfaceView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    (void)theme;
    if (m_pixels == nullptr) {
        canvas.FillRect(m_bounds, theme.palette.background);
        return;
    }
    if (m_sequence == nullptr) {
        canvas.DrawPixels(m_pixels, m_surface_width, m_surface_height, m_bounds);
        return;
    }

    // Seqlock : la sequence est impaire pendant un Draw de l'application. Une
    // copie qui chevauche une mise a jour est refaite, sinon le compositeur
    // pouvait afficher la moitie ancienne et la moitie nouvelle d'une fenetre.
    for (int attempt = 0; attempt < 4; ++attempt) {
        const std::uint32_t before =
            __atomic_load_n(m_sequence, __ATOMIC_ACQUIRE);
        if ((before & 1u) != 0) {
            (void)kernel::sched::Yield();
            continue;
        }
        canvas.DrawPixels(m_pixels, m_surface_width, m_surface_height, m_bounds);
        const std::uint32_t after =
            __atomic_load_n(m_sequence, __ATOMIC_ACQUIRE);
        if (before == after) {
            return;
        }
    }

    // L'application redessine sans interruption : une derniere copie peut etre
    // dechiree, mais elle reste preferable a une fenetre figee.
    canvas.DrawPixels(m_pixels, m_surface_width, m_surface_height, m_bounds);
}

void TextView::GotoLine(std::size_t line) {
    m_top_line = line;
}

void TextView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    const std::int32_t line_height = 16;
    const std::size_t visible = static_cast<std::size_t>(m_bounds.height / line_height);
    core::StringView text = m_text.View();
    core::BasicText<16> number_buffer;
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

void CodeEdit::Draw(gfx::Canvas& canvas, const Theme& theme) {
    TextView::Draw(canvas, theme);
    canvas.FillRect(gfx::Rect<std::int32_t>{m_bounds.Right() - 4, m_bounds.y + 4, 2,
                              m_bounds.height - 8},
                    theme.palette.accent.WithAlpha(120));
}

bool CodeEdit::OnEvent(const Event& event) {
    if (TextView::OnEvent(event)) return true;
    if (!m_focused || event.type != EventType::KeyDown || m_read_only) return false;
    if (event.key == static_cast<std::uint16_t>(Key::Backspace)) {
        if (!m_text.Empty()) {
            m_text.Truncate(m_text.Size() - 1);
            m_modified = true;
        }
        return true;
    }
    if (event.key == static_cast<std::uint16_t>(Key::Enter)) {
        m_text.Append('\n');
        m_modified = true;
        return true;
    }
    if (event.codepoint >= 0x20 && event.codepoint < 0x7F) {
        m_text.Append(static_cast<char>(event.codepoint));
        m_modified = true;
        return true;
    }
    return false;
}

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
        core::BasicText<96> text;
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

void MdView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    TextView::Draw(canvas, theme);
    m_headings = 0;
    core::StringView text = m_text.View();
    std::size_t start = 0;
    while (start < text.Size()) {
        std::size_t end = start;
        while (end < text.Size() && text[end] != '\n') ++end;
        if (end > start && text[start] == '#') ++m_headings;
        start = end + 1;
    }
}

void DocView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.background_alt);
    if (m_pages == 0) {
        TextIn(canvas, m_bounds, "Aucun document", theme.palette.text_dim,
               Alignment::Center);
        return;
    }
    const gfx::Rect<std::int32_t> page{m_bounds.x + 24, m_bounds.y + 16, m_bounds.width - 48,
                         m_bounds.height - 32};
    canvas.FillRect(page, theme.palette.surface);
    canvas.DrawRect(page, theme.palette.border);
    core::BasicText<32> label;
    label.Append("Page ");
    label.AppendSigned(m_current + 1);
    label.Append(" / ");
    label.AppendSigned(m_pages);
    TextIn(canvas, gfx::Rect<std::int32_t>{page.x, page.Bottom() - 24, page.width, 20}, label.View(),
           theme.palette.text_dim, Alignment::Center);
}

void ImageView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface_alt);
    if (m_state == State::Error) {
        TextIn(canvas, m_bounds, "Image indisponible", theme.palette.danger,
               Alignment::Center);
    } else if (m_state == State::Empty) {
        TextIn(canvas, m_bounds, "Aucune image", theme.palette.text_dim,
               Alignment::Center);
    } else {
        DrawIcon(canvas, IconButton::Icon::Star,
                 gfx::Rect<std::int32_t>{m_bounds.x + m_bounds.width / 2 - 24,
                           m_bounds.y + m_bounds.height / 2 - 24, 48, 48},
                 theme.palette.accent);
        TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.Bottom() - 24, m_bounds.width, 20},
               m_path.View(), theme.palette.text_dim, Alignment::Center);
    }
}

void Image::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface_alt);
    DrawIcon(canvas, IconButton::Icon::Star,
             gfx::Rect<std::int32_t>{m_bounds.x + m_bounds.width / 2 - 18,
                       m_bounds.y + m_bounds.height / 2 - 18, 36, 36},
             theme.palette.accent);
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.Bottom() - 20, m_bounds.width, 18},
           m_path.View(), theme.palette.text_dim, Alignment::Center);
}

gfx::Size<std::int32_t> Image::Measure(gfx::Size<std::int32_t> available) const {
    return gfx::Size<std::int32_t>{available.width, available.height};
}

bool Navigator::Push(Page& page) {
    if (m_depth >= MAX_PAGES) return false;
    m_pages[m_depth++] = &page;
    return true;
}

bool Navigator::Pop() {
    if (m_depth <= 1) return false;
    --m_depth;
    return true;
}

void Navigator::Arrange(gfx::Rect<std::int32_t> bounds) {
    Widget::Arrange(bounds);
    for (std::size_t index = 0; index < m_depth; ++index) {
        m_pages[index]->Arrange(bounds);
        m_pages[index]->SetVisible(index + 1 == m_depth);
    }
}

void Navigator::Draw(gfx::Canvas& canvas, const Theme& theme) {
    Page* page = Current();
    if (page != nullptr) page->Draw(canvas, theme);
}

bool Navigator::OnEvent(const Event& event) {
    Page* page = Current();
    return page != nullptr && page->OnEvent(event);
}

void RemoteView::Draw(gfx::Canvas& canvas, const Theme& theme) {
    canvas.FillRoundedRect(m_bounds, 4, theme.palette.surface);
    const char* label = "Deconnecte";
    gfx::Color color = theme.palette.text_dim;
    switch (m_status) {
    case Status::Connecting: label = "Connexion..."; color = theme.palette.warning; break;
    case Status::Connected: label = "Connecte"; color = theme.palette.success; break;
    case Status::Error: label = "Erreur"; color = theme.palette.danger; break;
    case Status::Empty: break;
    }
    TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x, m_bounds.y, m_bounds.width, 30}, label,
           color, Alignment::Center);
    if (!m_text.Empty()) {
        TextIn(canvas, gfx::Rect<std::int32_t>{m_bounds.x + 8, m_bounds.y + 36, m_bounds.width - 16,
                                 m_bounds.height - 40},
               m_text.View(), theme.palette.text_dim);
    }
}

} /* namespace aura::ui */
