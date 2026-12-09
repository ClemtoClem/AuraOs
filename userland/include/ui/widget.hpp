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

#include "core/text.hpp"
#include "gfx/canvas.hpp"
#include "gfx/geometry.hpp"
#include "ui/event.hpp"
#include "ui/theme.hpp"

namespace aura::ui {

    enum class Alignment : std::uint8_t { Start, Center, End };
    enum class Orientation : std::uint8_t { Horizontal, Vertical };

    /// Etat visuel commun a tous les widgets.
    struct WidgetStyle {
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
        Alignment align = Alignment::Start;
        bool wrap = false;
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

        void SetIdentifier(std::uint32_t identifier) { m_identifier = identifier; }
        [[nodiscard]] std::uint32_t Identifier() const { return m_identifier; }

        // --- Nom et style communs ---
        void SetName(core::StringView name) { m_name.Assign(name); }
        [[nodiscard]] core::StringView Name() const { return m_name.View(); }
        [[nodiscard]] const WidgetStyle& Style() const { return m_style; }
        [[nodiscard]] WidgetStyle& MutableStyle() { return m_style; }
        void SetStyle(const WidgetStyle& style) { m_style = style; }
        void SetBackground(gfx::Color color) { m_style.background = color; }
        void SetForeground(gfx::Color color) { m_style.foreground = color; }
        void SetAccent(gfx::Color color) { m_style.accent = color; }
        void SetBorder(gfx::Color color, std::int32_t thickness = 1) {
            m_style.border = color;
            m_style.border_thickness = thickness;
        }
        void SetRadius(std::int32_t radius) { m_style.radius = radius; }
        void SetPadding(std::int32_t padding) { m_style.padding = padding; InvalidateLayout(); }
        void SetMargin(std::int32_t margin) { m_style.margin = margin; InvalidateLayout(); }
        void SetGap(std::int32_t gap) { m_style.gap = gap; InvalidateLayout(); }
        void SetFlex(std::int32_t flex) { m_style.flex = flex; InvalidateLayout(); }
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

        void PaintBackground(gfx::Canvas& canvas, const Theme& theme) const {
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
        core::BasicText<48> m_name{};
        Action m_on_click = nullptr;
        void* m_click_context = nullptr;
        Action m_on_change = nullptr;
        void* m_change_context = nullptr;
    };

} /* namespace aura::ui */
