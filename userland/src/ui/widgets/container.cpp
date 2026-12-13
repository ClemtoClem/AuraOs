#include "ui/widgets/container.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

namespace {

    [[nodiscard]] std::int32_t ClampSize(std::int32_t value,
                                         std::int32_t minimum,
                                         std::int32_t maximum) {
        if (minimum > 0 && value < minimum) value = minimum;
        if (maximum > 0 && value > maximum) value = maximum;
        return value;
    }

} /* namespace */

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
    ArrangeScrolled(bounds.Inset(m_style.padding));
}

void Container::ArrangeWithContext(gfx::Rect<std::int32_t> bounds,
                                   const LayoutContext& context) {
    m_context = context;
    Widget::Arrange(bounds);
    ArrangeScrolled(bounds.Inset(m_style.padding));
}

void Container::ArrangeScrolled(gfx::Rect<std::int32_t> content) {
    if (m_style.overflow != Overflow::Scroll) {
        ArrangeChildren(content);
        return;
    }
    // La hauteur du contenu n'est connue qu'apres la disposition : on
    // dispose d'abord avec le decalage demande, puis on le borne. Un
    // conteneur neuf (reconstruction) garde ainsi le defilement restaure.
    gfx::Rect<std::int32_t> shifted = content;
    shifted.y -= m_style.scroll_y;
    ArrangeChildren(shifted);
    const std::int32_t maximum =
        m_content_height > content.height ? m_content_height - content.height : 0;
    if (m_style.scroll_y > maximum) {
        m_style.scroll_y = maximum;
        shifted = content;
        shifted.y -= m_style.scroll_y;
        ArrangeChildren(shifted);
    }
}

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
        // Un conteneur qui precise son alignement principal (Justify) suit
        // la distribution CSS : ses enfants gardent leur taille naturelle.
        const bool justified =
            (m_style.flags & static_cast<std::uint64_t>(StyleFlag::Justify)) != 0;
        if (grow_total == 0 && !any_explicit && !justified) {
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

gfx::Size<std::int32_t> Container::Measure(gfx::Size<std::int32_t> available) const {
    if (m_count == 0) {
        return gfx::Size<std::int32_t>{m_style.padding * 2, m_style.padding * 2};
    }
    const bool vertical = m_direction == Direction::Vertical;
    std::int32_t width = m_style.padding * 2;
    std::int32_t height = m_style.padding * 2;
    for (std::size_t index = 0; index < m_count; ++index) {
        const Widget& child = *m_children[index];
        gfx::Size<std::int32_t> measured = child.Measure(available);
        // Une taille explicite en pixels prime sur la mesure du contenu :
        // sinon un parent sous-estime un enfant de hauteur fixee (canevas).
        const WidgetStyle& style = child.Style();
        if (style.preferred_width > 0) measured.width = style.preferred_width;
        if (style.preferred_height > 0) measured.height = style.preferred_height;
        if (style.width.unit == Unit::Px) measured.width = style.width.value;
        if (style.height.unit == Unit::Px) measured.height = style.height.value;
        const std::int32_t margin = style.margin;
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
