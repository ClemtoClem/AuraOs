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
    gfx::Rect<std::int32_t> content = bounds.Inset(m_style.padding);
    if (m_style.overflow == Overflow::Scroll) {
        const std::int32_t viewport_height =
            bounds.height - m_style.padding * 2;
        const std::int32_t maximum =
            m_content_height > viewport_height
                ? m_content_height - viewport_height
                : 0;
        if (m_style.scroll_y > maximum) m_style.scroll_y = maximum;
        content.y -= m_style.scroll_y;
    }
    ArrangeChildren(content);
}

void Container::ArrangeWithContext(gfx::Rect<std::int32_t> bounds,
                                   const LayoutContext& context) {
    m_context = context;
    Widget::Arrange(bounds);
    gfx::Rect<std::int32_t> content = bounds.Inset(m_style.padding);
    if (m_style.overflow == Overflow::Scroll) {
        const std::int32_t viewport_height =
            bounds.height - m_style.padding * 2;
        const std::int32_t maximum =
            m_content_height > viewport_height
                ? m_content_height - viewport_height
                : 0;
        if (m_style.scroll_y > maximum) m_style.scroll_y = maximum;
        content.y -= m_style.scroll_y;
    }
    ArrangeChildren(content);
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
    if (m_count == 0) return;
    const bool vertical = m_direction == Direction::Vertical;
    const std::int32_t axis = vertical ? content.height : content.width;
    const std::int32_t cross_axis = vertical ? content.width : content.height;

    struct Item {
        Widget* widget = nullptr;
        std::int32_t margin = 0;
        std::int32_t basis = 0;
        std::int32_t main = 0;
        std::int32_t cross = 0;
        std::int32_t min_main = 0;
        std::int32_t max_main = 0;
        std::int32_t min_cross = 0;
        std::int32_t max_cross = 0;
        std::int32_t grow = 0;
        std::int32_t shrink = 1;
        bool explicit_main = false;
    };

    Item relative[Container::MAX_CHILDREN]{};
    Widget* absolute[Container::MAX_CHILDREN]{};
    std::size_t relative_count = 0;
    std::size_t absolute_count = 0;
    std::int32_t margin_total = 0;
    std::int32_t basis_total = 0;
    std::int32_t grow_total = 0;
    bool any_explicit = false;

    LayoutContext item_context = m_context;
    item_context.parent_w = content.width;
    item_context.parent_h = content.height;

    for (std::size_t index = 0; index < m_count; ++index) {
        Widget* child = m_children[index];
        if (child == nullptr || !child->Visible()) continue;
        if (child->GetPosition() == Position::Absolute) {
            absolute[absolute_count++] = child;
            continue;
        }
        const WidgetStyle& style = child->Style();
        Item& item = relative[relative_count++];
        item.widget = child;
        item.margin = style.margin;
        item.grow = style.flex;
        item.shrink = style.flex_shrink > 0 ? style.flex_shrink : 1;
        if (m_style.overflow == Overflow::Scroll && vertical) {
            item.shrink = 0;  // un conteneur defilant ne compresse pas son contenu
        }
        margin_total += item.margin * 2;

        const gfx::Size<std::int32_t> measured = child->Measure(gfx::Size<std::int32_t>{
            content.width - item.margin * 2, content.height - item.margin * 2});
        std::int32_t natural_main = vertical ? measured.height : measured.width;
        std::int32_t natural_cross = vertical ? measured.width : measured.height;

        const Dimension dimension_main = vertical ? style.height : style.width;
        const Dimension dimension_cross = vertical ? style.width : style.height;
        const std::int32_t preferred_main =
            vertical ? style.preferred_height : style.preferred_width;
        const std::int32_t preferred_cross =
            vertical ? style.preferred_width : style.preferred_height;
        if (dimension_main.IsSet()) {
            natural_main = Resolve(dimension_main, item_context, natural_main);
            item.explicit_main = true;
        } else if (preferred_main > 0) {
            natural_main = preferred_main;
            item.explicit_main = true;
        }
        if (dimension_cross.IsSet()) {
            natural_cross = Resolve(dimension_cross, item_context, natural_cross);
        } else if (preferred_cross > 0) {
            natural_cross = preferred_cross;
        }
        if (item.explicit_main) any_explicit = true;

        item.min_main = vertical ? style.min_height : style.min_width;
        item.max_main = vertical ? style.max_height : style.max_width;
        item.min_cross = vertical ? style.min_width : style.min_height;
        item.max_cross = vertical ? style.max_height : style.max_width;
        if (item.max_main <= 0) item.max_main = 0x7FFFFFFF;
        if (item.max_cross <= 0) item.max_cross = 0x7FFFFFFF;
        item.basis = ClampSize(natural_main, item.min_main, item.max_main);
        item.main = item.basis;
        item.cross = ClampSize(natural_cross, item.min_cross, item.max_cross);
        basis_total += item.basis;
        grow_total += item.grow;
    }

    const std::int32_t count = static_cast<std::int32_t>(relative_count);
    const std::int32_t gaps = count > 1 ? m_style.gap * (count - 1) : 0;

    if (relative_count != 0) {
        if (grow_total == 0 && !any_explicit) {
            // Compatibilite : repartition egale historique.
            const std::int32_t available = axis - gaps - margin_total;
            const std::int32_t each = available > 0 ? available / count : 0;
            std::int32_t cursor = 0;
            for (std::size_t index = 0; index < relative_count; ++index) {
                Item& item = relative[index];
                const bool last = index + 1 == relative_count;
                const std::int32_t length =
                    last ? axis - cursor - item.margin : each;
                const std::int32_t offset = cursor + item.margin;
                if (vertical) {
                    item.widget->ArrangeWithContext(gfx::Rect<std::int32_t>{
                        content.x + item.margin, content.y + offset,
                        content.width - item.margin * 2,
                        length > 0 ? length : 0}, item_context);
                } else {
                    item.widget->ArrangeWithContext(gfx::Rect<std::int32_t>{
                        content.x + offset, content.y + item.margin,
                        length > 0 ? length : 0,
                        content.height - item.margin * 2}, item_context);
                }
                cursor += each + item.margin * 2 + m_style.gap;
            }
        } else {
            // Distribution CSS grow/shrink avec freezing min/max.
            std::int32_t free_space = axis - gaps - margin_total - basis_total;
            bool frozen[Container::MAX_CHILDREN]{};
            if (free_space > 0) {
                std::int32_t remaining = free_space;
                bool any_unfrozen = false;
                for (std::size_t index = 0; index < relative_count; ++index) {
                    Item& item = relative[index];
                    item.main = item.basis;
                    frozen[index] = item.grow <= 0 ||
                                    item.min_main == item.max_main;
                    if (!frozen[index]) any_unfrozen = true;
                }
                for (std::size_t iteration = 0;
                     iteration <= relative_count && any_unfrozen; ++iteration) {
                    std::int32_t weight = 0;
                    for (std::size_t index = 0; index < relative_count; ++index) {
                        if (!frozen[index]) weight += relative[index].grow;
                    }
                    if (weight == 0) break;
                    std::int32_t consumed = 0;
                    for (std::size_t index = 0; index < relative_count; ++index) {
                        Item& item = relative[index];
                        if (frozen[index]) continue;
                        const std::int32_t share = (remaining * item.grow) / weight;
                        std::int32_t target = item.main + share;
                        const std::int32_t clamped =
                            ClampSize(target, item.min_main, item.max_main);
                        if (clamped != target) {
                            frozen[index] = true;
                        }
                        consumed += clamped - item.main;
                        item.main = clamped;
                    }
                    remaining -= consumed;
                    if (remaining <= 0) break;
                    any_unfrozen = false;
                    for (std::size_t index = 0; index < relative_count; ++index) {
                        if (!frozen[index] && relative[index].max_main >
                                                  relative[index].main) {
                            any_unfrozen = true;
                            break;
                        }
                    }
                }
            } else if (free_space < 0) {
                const std::int32_t deficit = -free_space;
                std::int32_t shrink_weight = 0;
                for (std::size_t index = 0; index < relative_count; ++index) {
                    Item& item = relative[index];
                    item.main = item.basis;
                    frozen[index] = item.shrink <= 0 ||
                                    item.min_main >= item.max_main;
                    shrink_weight += item.shrink * (item.basis > 0 ? item.basis : 1);
                }
                std::int32_t remaining = deficit;
                for (std::size_t iteration = 0;
                     iteration <= relative_count && remaining > 0; ++iteration) {
                    std::int32_t weight = 0;
                    for (std::size_t index = 0; index < relative_count; ++index) {
                        if (!frozen[index]) {
                            weight += relative[index].shrink *
                                      (relative[index].basis > 0
                                           ? relative[index].basis
                                           : 1);
                        }
                    }
                    if (weight == 0) break;
                    std::int32_t consumed = 0;
                    bool newly_frozen = false;
                    for (std::size_t index = 0; index < relative_count; ++index) {
                        Item& item = relative[index];
                        if (frozen[index]) continue;
                        const std::int32_t weight_i =
                            item.shrink * (item.basis > 0 ? item.basis : 1);
                        const std::int32_t share =
                            (remaining * weight_i) / weight;
                        const std::int32_t target = item.main - share;
                        const std::int32_t clamped =
                            ClampSize(target, item.min_main, item.max_main);
                        if (clamped != target) newly_frozen = true;
                        consumed += item.main - clamped;
                        item.main = clamped;
                    }
                    remaining -= consumed;
                    if (remaining <= 0) break;
                    if (!newly_frozen) break;
                    for (std::size_t index = 0; index < relative_count; ++index) {
                        if (relative[index].main <= relative[index].min_main) {
                            frozen[index] = true;
                        }
                    }
                }
            } else {
                for (std::size_t index = 0; index < relative_count; ++index) {
                    relative[index].main = relative[index].basis;
                }
            }

            std::int32_t used = gaps + margin_total;
            for (std::size_t index = 0; index < relative_count; ++index) {
                used += relative[index].main;
            }
            std::int32_t cursor = 0;
            std::int32_t extra_gap = 0;
            const std::int32_t remaining = axis - used;
            if (remaining > 0) {
                switch (m_style.justify) {
                case Justify::Start: break;
                case Justify::Center: cursor = remaining / 2; break;
                case Justify::End: cursor = remaining; break;
                case Justify::SpaceBetween:
                    if (relative_count > 1) {
                        extra_gap = remaining /
                                    static_cast<std::int32_t>(relative_count - 1);
                    }
                    break;
                case Justify::SpaceAround:
                    extra_gap = remaining / static_cast<std::int32_t>(relative_count);
                    cursor = extra_gap / 2;
                    break;
                }
            }
            for (std::size_t index = 0; index < relative_count; ++index) {
                Item& item = relative[index];
                Align align = item.widget->Style().align_self;
                if ((item.widget->Style().flags &
                     static_cast<std::uint64_t>(StyleFlag::AlignSelf)) == 0) {
                    align = m_style.align_items;
                }
                std::int32_t cross_size = item.cross;
                if (align == Align::Stretch) {
                    cross_size = ClampSize(cross_axis - item.margin * 2,
                                           item.min_cross, item.max_cross);
                }
                std::int32_t cross_position = item.margin;
                const std::int32_t slack =
                    cross_axis - cross_size - item.margin * 2;
                if (align == Align::Center && slack > 0) {
                    cross_position += slack / 2;
                } else if (align == Align::End && slack > 0) {
                    cross_position += slack;
                }
                const std::int32_t main_position = cursor + item.margin;
                if (vertical) {
                    item.widget->ArrangeWithContext(gfx::Rect<std::int32_t>{
                        content.x + cross_position, content.y + main_position,
                        cross_size, item.main}, item_context);
                } else {
                    item.widget->ArrangeWithContext(gfx::Rect<std::int32_t>{
                        content.x + main_position, content.y + cross_position,
                        item.main, cross_size}, item_context);
                }
                cursor += item.main + item.margin * 2 + m_style.gap + extra_gap;
            }
        }
    }

    // Enfants hors flux : position, dimensions et ancre.
    for (std::size_t index = 0; index < absolute_count; ++index) {
        Widget& child = *absolute[index];
        const WidgetStyle& style = child.Style();
        const gfx::Size<std::int32_t> measured =
            child.Measure(gfx::Size<std::int32_t>{content.width, content.height});
        std::int32_t width = style.preferred_width > 0
                                 ? style.preferred_width
                                 : (style.width.IsSet()
                                        ? Resolve(style.width, item_context,
                                                  measured.width)
                                        : measured.width);
        std::int32_t height = style.preferred_height > 0
                                  ? style.preferred_height
                                  : (style.height.IsSet()
                                         ? Resolve(style.height, item_context,
                                                   measured.height)
                                         : measured.height);
        std::int32_t x = content.x;
        std::int32_t y = content.y;
        switch (style.anchor) {
        case Anchor::Center:
            x = content.x + (content.width - width) / 2;
            y = content.y + (content.height - height) / 2;
            break;
        case Anchor::Top:
            x = content.x + (content.width - width) / 2;
            break;
        case Anchor::Bottom:
            x = content.x + (content.width - width) / 2;
            y = content.Bottom() - height;
            break;
        case Anchor::Left:
            y = content.y + (content.height - height) / 2;
            break;
        case Anchor::Right:
            x = content.Right() - width;
            y = content.y + (content.height - height) / 2;
            break;
        case Anchor::TopLeft:
            break;
        case Anchor::TopRight:
            x = content.Right() - width;
            break;
        case Anchor::BottomLeft:
            y = content.Bottom() - height;
            break;
        case Anchor::BottomRight:
            x = content.Right() - width;
            y = content.Bottom() - height;
            break;
        case Anchor::None:
            break;
        }
        if (style.pos_x.IsSet()) x = content.x + Resolve(style.pos_x, item_context, 0);
        if (style.pos_y.IsSet()) y = content.y + Resolve(style.pos_y, item_context, 0);
        child.ArrangeWithContext(gfx::Rect<std::int32_t>{
            x + style.margin, y + style.margin, width, height}, item_context);
    }

    std::int32_t extent = 0;
    for (std::size_t index = 0; index < relative_count; ++index) {
        const Widget& child = *relative[index].widget;
        if (!child.Visible()) continue;
        const std::int32_t bottom = child.Bounds().Bottom() - content.y;
        if (bottom > extent) extent = bottom;
    }
    for (std::size_t index = 0; index < absolute_count; ++index) {
        const Widget& child = *absolute[index];
        if (!child.Visible()) continue;
        const std::int32_t bottom = child.Bounds().Bottom() - content.y;
        if (bottom > extent) extent = bottom;
    }
    m_content_height = extent;
}

void Container::Draw(gfx::Canvas& canvas, const Theme& theme) {
    PaintBackground(canvas, theme);
    const bool clipped = m_style.overflow != Overflow::Visible;
    if (clipped) canvas.PushClip(m_bounds);
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_children[index]->Visible()) {
            m_children[index]->Draw(canvas, theme);
        }
    }
    if (clipped) canvas.PopClip();

    if (m_style.overflow == Overflow::Scroll) {
        const std::int32_t viewport = m_bounds.height - m_style.padding * 2;
        if (m_content_height > viewport && viewport > 0) {
            const gfx::Rect<std::int32_t> track{
                m_bounds.Right() - 8, m_bounds.y + m_style.padding, 6,
                viewport};
            canvas.FillRoundedRect(track, 3, theme.palette.surface_alt);
            std::int32_t thumb =
                (track.height * viewport) / m_content_height;
            if (thumb < 12) thumb = 12;
            if (thumb > track.height) thumb = track.height;
            const std::int32_t travel = track.height - thumb;
            const std::int32_t maximum = m_content_height - viewport;
            const std::int32_t offset =
                maximum <= 0 ? 0 : (m_style.scroll_y * travel) / maximum;
            canvas.FillRoundedRect(
                gfx::Rect<std::int32_t>{track.x, track.y + offset, track.width,
                                        thumb},
                3, theme.palette.text_dim);
        }
    }
}

bool Container::OnEvent(const Event& event) {
    if (m_style.overflow == Overflow::Scroll &&
        event.type == EventType::Wheel && event.wheel != 0 &&
        m_bounds.Contains(event.position)) {
        const std::int32_t viewport = m_bounds.height - m_style.padding * 2;
        const std::int32_t maximum =
            m_content_height > viewport ? m_content_height - viewport : 0;
        m_style.scroll_y -= event.wheel * 32;
        if (m_style.scroll_y < 0) m_style.scroll_y = 0;
        if (m_style.scroll_y > maximum) m_style.scroll_y = maximum;
        InvalidateLayout();
        return true;
    }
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
    if (m_bold) {
        canvas.DrawTextClipped(m_bounds, x + 1, y, m_text.View(), ColorFor(theme),
                               m_scale);
    }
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
