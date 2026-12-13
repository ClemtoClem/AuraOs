#pragma once

/**
 * @file widget.hpp
 * @brief Contrat commun et etat de style des widgets Aura.
 *
 * Chaque composant herite de `Widget`, possede un `Builder` imbrique qui
 * herite de `ui::Builder`, et peut surcharger `Arrange`, `Draw`, `OnEvent`,
 * `Measure` ainsi que les methodes de configuration de son builder.
 *
 * L'arbre reste statique : les widgets ne s'allouent pas entre eux. Le builder
 * configure une instance existante et rend une reference stable. Les methodes
 * `Builder::ApplyStyle` et `Builder::Build` sont virtuelles : un widget peut
 * personnaliser l'application de son style sans modifier les autres.
 */

#include <cstdint>

#include "lib/text.hpp"
#include "gfx/canvas.hpp"
#include "gfx/geometry.hpp"
#include "ui/css.hpp"
#include "ui/event.hpp"
#include "ui/theme.hpp"

namespace aura::ui {

    using WidgetId = std::uint32_t;
    constexpr WidgetId kInvalidWidgetId = 0;

    enum class Alignment : std::uint8_t { Start, Center, End };
    enum class Orientation : std::uint8_t { Horizontal, Vertical };
    enum class Position : std::uint8_t { Relative, Absolute };
    enum class Anchor : std::uint8_t {
        None, Center, Top, Bottom, Left, Right,
        TopLeft, TopRight, BottomLeft, BottomRight
    };

    enum class StyleFlag : std::uint64_t {
        None = 0,
        FlowDir = 1ull << 0,
        Justify = 1ull << 1,
        AlignItems = 1ull << 2,
        AlignSelf = 1ull << 3,
        Gap = 1ull << 4,
        FlexGrow = 1ull << 5,
        FlexShrink = 1ull << 6,
        Width = 1ull << 7,
        Height = 1ull << 8,
        MinWidth = 1ull << 9,
        MinHeight = 1ull << 10,
        MaxWidth = 1ull << 11,
        MaxHeight = 1ull << 12,
        FontSize = 1ull << 13,
        Margin = 1ull << 14,
        Padding = 1ull << 15,
        Border = 1ull << 16,
        Radius = 1ull << 17,
        Background = 1ull << 18,
        Foreground = 1ull << 19,
        Accent = 1ull << 20,
        Overflow = 1ull << 21,
        Bold = 1ull << 22,
        Shadow = 1ull << 23,
        Position = 1ull << 24,
    };

    constexpr std::uint64_t operator|(StyleFlag a, StyleFlag b) {
        return static_cast<std::uint64_t>(a) | static_cast<std::uint64_t>(b);
    }

    /// Etat visuel commun a tous les widgets.
    struct WidgetStyle {
        std::uint64_t flags = 0;
        gfx::Color background = gfx::Color{0, 0, 0, 0};
        gfx::Color foreground = gfx::Color::Rgb(0xE6EAF0);
        gfx::Color border = gfx::Color{0, 0, 0, 0};
        gfx::Color accent = gfx::Color::Rgb(0x4C9AFF);
        std::int32_t border_thickness = 0;
        std::int32_t radius = 0;
        std::int32_t padding = 0;
        std::int32_t margin = 0;
        std::int32_t gap = 0;
        std::int32_t flex = 0;
        std::int32_t min_width = 0;
        std::int32_t min_height = 0;
        std::int32_t max_width = 0;
        std::int32_t max_height = 0;
        std::int32_t preferred_width = 0;
        std::int32_t preferred_height = 0;
        Alignment align = Alignment::Start;
        bool wrap = false;

        // Flexbox et unites riches (concepts du moteur C).
        FlowDirection flow = FlowDirection::Column;
        Justify justify = Justify::Start;
        Align align_items = Align::Stretch;
        Align align_self = Align::Stretch;
        std::int32_t flex_shrink = 1;
        Dimension width{};
        Dimension height{};
        Dimension pos_x{};
        Dimension pos_y{};
        Position position = Position::Relative;
        Anchor anchor = Anchor::None;
        Overflow overflow = Overflow::Visible;
        Dimension font_size{};
        Dimension min_font_size{};
        Dimension max_font_size{};
        std::int32_t resolved_font_size = 16;
        bool bold = false;
        Shadow shadow{};
        std::int32_t scroll_y = 0;
    };

    class Widget {
    public:
        Widget() = default;
        Widget(const Widget&) = delete;
        Widget& operator=(const Widget&) = delete;
        virtual ~Widget() = default;

        [[nodiscard]] const gfx::Rect<std::int32_t>& Bounds() const { return m_bounds; }
        virtual void Arrange(gfx::Rect<std::int32_t> bounds) {
            m_bounds = bounds;
            m_layout_dirty = false;
        }
        virtual void ArrangeWithContext(gfx::Rect<std::int32_t> bounds,
                                        const LayoutContext& context) {
            (void)context;
            Arrange(bounds);
        }

        /// Invalide la disposition et la mesure de ce widget et de ses ancetres
        /// lorsque le conteneur sait le propager.
        void InvalidateLayout() { m_layout_dirty = true; }
        [[nodiscard]] bool LayoutDirty() const { return m_layout_dirty; }

        virtual void Draw(gfx::Canvas& canvas, const Theme& theme) = 0;
        virtual bool OnEvent(const Event& event) {
            (void)event;
            return false;
        }

        [[nodiscard]] virtual gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const {
            return gfx::Size<std::int32_t>{available.width, available.height};
        }

        [[nodiscard]] bool Visible() const { return m_visible; }
        void SetVisible(bool visible) { m_visible = visible; InvalidateLayout(); }
        [[nodiscard]] bool Enabled() const { return m_enabled; }
        void SetEnabled(bool enabled) { m_enabled = enabled; }
        [[nodiscard]] bool Focusable() const { return m_focusable; }
        void SetFocusable(bool focusable) { m_focusable = focusable; }

        [[nodiscard]] bool HasFocus() const { return m_focused; }
        virtual void SetFocus(bool focused) { m_focused = focused; }

        void SetId(WidgetId identifier) { m_identifier = identifier; }
        [[nodiscard]] WidgetId Id() const { return m_identifier; }
        void SetIdentifier(WidgetId identifier) { SetId(identifier); }
        [[nodiscard]] WidgetId Identifier() const { return Id(); }

        void SetPreferredWidth(std::int32_t width) {
            m_style.preferred_width = width;
            InvalidateLayout();
        }
        void SetPreferredHeight(std::int32_t height) {
            m_style.preferred_height = height;
            InvalidateLayout();
        }
        [[nodiscard]] std::int32_t PreferredWidth() const {
            return m_style.preferred_width;
        }
        [[nodiscard]] std::int32_t PreferredHeight() const {
            return m_style.preferred_height;
        }
        void SetPosition(Position position) {
            m_style.position = position;
            Mark(StyleFlag::Position);
        }
        void SetAnchor(Anchor anchor) {
            m_style.anchor = anchor;
            Mark(StyleFlag::Position);
        }
        [[nodiscard]] Position GetPosition() const { return m_style.position; }
        [[nodiscard]] Anchor GetAnchor() const { return m_style.anchor; }

        virtual void SetBold(bool) {}
        virtual void SetFontSize(std::int32_t) {}
        virtual bool AddChild(Widget&) { return false; }
        [[nodiscard]] virtual std::size_t ChildCount() const { return 0; }
        [[nodiscard]] virtual Widget* ChildAt(std::size_t) const { return nullptr; }
        void SetMinFontSize(Dimension size) {
            m_style.min_font_size = size;
            Mark(StyleFlag::FontSize);
        }
        void SetMaxFontSize(Dimension size) {
            m_style.max_font_size = size;
            Mark(StyleFlag::FontSize);
        }

        void SetWidth(Dimension width) {
            m_style.width = width;
            Mark(StyleFlag::Width);
        }
        void SetHeight(Dimension height) {
            m_style.height = height;
            Mark(StyleFlag::Height);
        }
        void SetPositionX(Dimension x) {
            m_style.pos_x = x;
            Mark(StyleFlag::Position);
        }
        void SetPositionY(Dimension y) {
            m_style.pos_y = y;
            Mark(StyleFlag::Position);
        }
        void SetJustify(Justify justify) {
            m_style.justify = justify;
            Mark(StyleFlag::Justify);
        }
        void SetAlignItems(Align align) {
            m_style.align_items = align;
            Mark(StyleFlag::AlignItems);
        }
        void SetAlignSelf(Align align) {
            m_style.align_self = align;
            Mark(StyleFlag::AlignSelf);
        }
        void SetFlexGrow(std::int32_t flex) {
            m_style.flex = flex;
            Mark(StyleFlag::FlexGrow);
        }
        void SetFlexShrink(std::int32_t shrink) {
            m_style.flex_shrink = shrink;
            Mark(StyleFlag::FlexShrink);
        }
        void SetOverflow(Overflow overflow) {
            m_style.overflow = overflow;
            Mark(StyleFlag::Overflow);
        }
        void SetShadow(Shadow shadow) {
            m_style.shadow = shadow;
            Mark(StyleFlag::Shadow);
        }
        void ClearShadow() {
            m_style.shadow = Shadow{};
            Mark(StyleFlag::Shadow);
        }
        void ApplyStyleOverlay(const WidgetStyle& source,
                               std::uint64_t mask = ~0ull) {
            const auto set = [&](StyleFlag flag, auto& destination,
                                 const auto& value) {
                const std::uint64_t bit = static_cast<std::uint64_t>(flag);
                if ((source.flags & bit) != 0 && (mask & bit) != 0) {
                    destination = value;
                }
            };
            set(StyleFlag::Background, m_style.background, source.background);
            set(StyleFlag::Foreground, m_style.foreground, source.foreground);
            set(StyleFlag::Accent, m_style.accent, source.accent);
            set(StyleFlag::Border, m_style.border, source.border);
            set(StyleFlag::Radius, m_style.radius, source.radius);
            set(StyleFlag::Padding, m_style.padding, source.padding);
            set(StyleFlag::Margin, m_style.margin, source.margin);
            set(StyleFlag::Gap, m_style.gap, source.gap);
            set(StyleFlag::FlexGrow, m_style.flex, source.flex);
            set(StyleFlag::FlexShrink, m_style.flex_shrink, source.flex_shrink);
            set(StyleFlag::Width, m_style.width, source.width);
            set(StyleFlag::Height, m_style.height, source.height);
            set(StyleFlag::FontSize, m_style.font_size, source.font_size);
            set(StyleFlag::Overflow, m_style.overflow, source.overflow);
            set(StyleFlag::Shadow, m_style.shadow, source.shadow);
            m_style.flags |= source.flags & mask;
            InvalidateLayout();
        }

        // --- Nom et style communs ---
        void SetName(aura::kernel::lib::StringView name) { m_name.Assign(name); }
        [[nodiscard]] aura::kernel::lib::StringView Name() const { return m_name.View(); }
        [[nodiscard]] const WidgetStyle& Style() const { return m_style; }
        [[nodiscard]] WidgetStyle& MutableStyle() { return m_style; }
        void SetStyle(const WidgetStyle& style) { m_style = style; }
        void SetBackground(gfx::Color color) {
            m_style.background = color;
            Mark(StyleFlag::Background);
        }
        void SetForeground(gfx::Color color) {
            m_style.foreground = color;
            Mark(StyleFlag::Foreground);
        }
        void SetAccent(gfx::Color color) {
            m_style.accent = color;
            Mark(StyleFlag::Accent);
        }
        void SetBorder(gfx::Color color, std::int32_t thickness = 1) {
            m_style.border = color;
            m_style.border_thickness = thickness;
            Mark(StyleFlag::Border);
        }
        void SetRadius(std::int32_t radius) {
            m_style.radius = radius;
            Mark(StyleFlag::Radius);
        }
        void SetPadding(std::int32_t padding) {
            m_style.padding = padding;
            Mark(StyleFlag::Padding);
        }
        void SetMargin(std::int32_t margin) {
            m_style.margin = margin;
            Mark(StyleFlag::Margin);
        }
        void SetGap(std::int32_t gap) {
            m_style.gap = gap;
            Mark(StyleFlag::Gap);
        }
        void SetFlex(std::int32_t flex) {
            m_style.flex = flex;
            Mark(StyleFlag::FlexGrow);
        }
        void SetMinWidth(std::int32_t value) { m_style.min_width = value; InvalidateLayout(); }
        void SetMinHeight(std::int32_t value) { m_style.min_height = value; InvalidateLayout(); }
        void SetMaxWidth(std::int32_t value) { m_style.max_width = value; InvalidateLayout(); }
        void SetMaxHeight(std::int32_t value) { m_style.max_height = value; InvalidateLayout(); }
        void SetAlignment(Alignment align) { m_style.align = align; }
        void SetWrap(bool wrap) { m_style.wrap = wrap; }

        // --- Actions generiques ---
        using Action = void (*)(void* context, Widget& widget);
        void SetOnClick(Action action, void* context) {
            m_on_click = action;
            m_click_context = context;
        }
        [[nodiscard]] bool HasOnClick() const { return m_on_click != nullptr; }
        void SetOnChange(Action action, void* context) {
            m_on_change = action;
            m_change_context = context;
        }

        [[nodiscard]] gfx::Rect<std::int32_t> ContentBounds() const {
            return m_bounds.Inset(m_style.padding);
        }

        /// Couleur de premier plan demandee explicitement, sinon `fallback`
        /// (en general une couleur du theme courant). La valeur par defaut du
        /// style est celle du theme sombre : l'utiliser telle quelle rendait
        /// le texte illisible en theme clair.
        [[nodiscard]] gfx::Color ForegroundOr(gfx::Color fallback) const {
            return (m_style.flags & static_cast<std::uint64_t>(StyleFlag::Foreground)) != 0
                       ? m_style.foreground
                       : fallback;
        }

        void PaintBackground(gfx::Canvas& canvas, const Theme& theme) const {
            if (m_style.shadow.enabled && !m_bounds.Empty()) {
                gfx::Color shadow = m_style.shadow.color;
                if (shadow.alpha == 0) shadow = theme.palette.shadow;
                const std::int32_t layers = 3;
                for (std::int32_t layer = layers; layer >= 1; --layer) {
                    const std::int32_t expand =
                        m_style.shadow.spread +
                        (m_style.shadow.blur * layer) / layers;
                    gfx::Color tint = shadow;
                    tint.alpha = static_cast<std::uint8_t>(
                        (static_cast<std::uint32_t>(shadow.alpha) *
                         static_cast<std::uint32_t>(layer)) /
                        static_cast<std::uint32_t>(layers + 1));
                    canvas.FillRoundedRect(
                        gfx::Rect<std::int32_t>{
                            m_bounds.x + m_style.shadow.offset_x - expand,
                            m_bounds.y + m_style.shadow.offset_y - expand,
                            m_bounds.width + expand * 2,
                            m_bounds.height + expand * 2},
                        m_style.radius + expand, tint);
                }
            }
            if (m_style.background.alpha != 0) {
                if (m_style.radius > 0) {
                    canvas.FillRoundedRect(m_bounds, m_style.radius, m_style.background);
                } else {
                    canvas.FillRect(m_bounds, m_style.background);
                }
            }
            if (m_style.border.alpha != 0 && m_style.border_thickness > 0) {
                canvas.DrawRoundedRect(m_bounds, m_style.radius, m_style.border,
                                       m_style.border_thickness);
            }
            (void)theme;
        }

    protected:
        void Mark(StyleFlag flag) {
            m_style.flags |= static_cast<std::uint64_t>(flag);
            InvalidateLayout();
        }
        void NotifyClick() {
            if (m_on_click != nullptr) m_on_click(m_click_context, *this);
        }
        void NotifyChange() {
            if (m_on_change != nullptr) m_on_change(m_change_context, *this);
        }

        gfx::Rect<std::int32_t> m_bounds{};
        WidgetStyle m_style{};
        bool m_visible = true;
        bool m_enabled = true;
        bool m_focusable = false;
        bool m_focused = false;
        bool m_layout_dirty = true;
        std::uint32_t m_identifier = 0;
        aura::kernel::lib::BasicText<48> m_name{};
        Action m_on_click = nullptr;
        void* m_click_context = nullptr;
        Action m_on_change = nullptr;
        void* m_change_context = nullptr;
    };

} /* namespace aura::ui */
