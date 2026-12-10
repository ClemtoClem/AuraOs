#pragma once

/**
 * @file widgets.hpp
 * @brief Bibliotheque de widgets Aura, portee en C++ depuis SDL-UI.
 *
 * Tous les composants heritent de `ui::Widget`. Chacun expose un `Builder`
 * imbrique qui herite de `ui::Builder` ; les methodes de configuration sont
 * chainables et peuvent etre surchargees dans le builder du widget.
 *
 * Les implementations restent deterministes et bornees : tableaux fixes,
 * aucun allocateur dans le chemin de rendu. Les widgets complexes (editeur,
 * document, navigateur) fournissent le contrat et un rendu simplifie, pret a
 * recevoir un backend plus riche sans changer l'arbre.
 */

#include <cstddef>
#include <cstdint>

#include "core/text.hpp"
#include "gfx/canvas.hpp"
#include "ui/builder.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace aura::ui {

    enum class Role : std::uint8_t { Normal, Dim, Accent, Success, Danger, Warning };
    enum class ImageFit : std::uint8_t { Contain, Cover, Fill, Center };
    enum class ItemViewMode : std::uint8_t { List, Grid };
    enum class Ellipsis : std::uint8_t { None, End, Middle };

#define AURA_DEFAULT_WIDGET_BUILDER(WidgetClass)                                      \
    class Builder : public ::aura::ui::Builder {                                      \
    public:                                                                           \
        Builder(WidgetClass& widget, const Theme& theme)                              \
            : ::aura::ui::Builder(widget, theme) {}                                   \
    }

    // ========================================================================
    // CONTENEURS
    // ========================================================================

    class Container : public Widget {
    public:
        static constexpr std::size_t MAX_CHILDREN = 24;
        enum class Direction : std::uint8_t { Vertical, Horizontal };

        explicit Container(Direction direction = Direction::Vertical)
            : m_direction(direction) {
            m_style.padding = 0;
        }

        bool Add(Widget& child);
        bool AddChild(Widget& child) override { return Add(child); }
        void ClearChildren();
        void Arrange(gfx::Rect<std::int32_t> bounds) override;
        void ArrangeWithContext(gfx::Rect<std::int32_t> bounds,
                                const LayoutContext& context) override;
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        [[nodiscard]] std::size_t ChildCount() const override { return m_count; }
        [[nodiscard]] Widget* ChildAt(std::size_t index) const override {
            return index < m_count ? m_children[index] : nullptr;
        }
        void SetPadding(std::int32_t padding) {
            m_style.padding = padding;
            InvalidateLayout();
        }
        void SetGap(std::int32_t gap) {
            m_style.gap = gap;
            InvalidateLayout();
        }
        void SetDirection(Direction direction) {
            m_direction = direction;
            InvalidateLayout();
        }
        void SetScrollY(std::int32_t offset) {
            m_style.scroll_y = offset < 0 ? 0 : offset;
            InvalidateLayout();
        }
        [[nodiscard]] std::int32_t ScrollY() const { return m_style.scroll_y; }
        [[nodiscard]] std::int32_t ContentHeight() const { return m_content_height; }
        [[nodiscard]] Direction GetDirection() const { return m_direction; }

        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Container& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Direction(Direction direction) {
                m_self.SetDirection(direction);
                return *this;
            }
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
            Builder& Padding(std::int32_t value) {
                m_self.SetPadding(value);
                return *this;
            }
            Builder& Gap(std::int32_t value) {
                m_self.SetGap(value);
                return *this;
            }
        private:
            Container& m_self;
        };

    protected:
        void ArrangeChildren(gfx::Rect<std::int32_t> content);
        Widget* m_children[MAX_CHILDREN]{};
        std::size_t m_count = 0;
        Direction m_direction = Direction::Vertical;
        LayoutContext m_context{};
        std::int32_t m_content_height = 0;
    };

    class Panel : public Container {
    public:
        Panel() : Container(Direction::Vertical) {}
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Panel& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
        private:
            Panel& m_self;
        };
    };

    class ScrollView : public Container {
    public:
        ScrollView() : Container(Direction::Vertical) { m_focusable = true; }
        void SetScroll(std::int32_t offset) { m_scroll = offset; }
        [[nodiscard]] std::int32_t Scroll() const { return m_scroll; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(ScrollView& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
            Builder& Scroll(std::int32_t offset) {
                m_self.SetScroll(offset);
                return *this;
            }
        private:
            ScrollView& m_self;
        };
    private:
        std::int32_t m_scroll = 0;
    };

    class Grid : public Container {
    public:
        Grid() : Container(Direction::Vertical) {}
        void SetColumns(std::int32_t min_width, std::int32_t max_columns);
        [[nodiscard]] std::int32_t ColumnCount() const { return m_columns; }
        void Arrange(gfx::Rect<std::int32_t> bounds) override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Grid& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Columns(std::int32_t min_width, std::int32_t max_columns) {
                m_self.SetColumns(min_width, max_columns);
                return *this;
            }
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
        private:
            Grid& m_self;
        };
    private:
        std::int32_t m_min_column_width = 120;
        std::int32_t m_max_columns = 4;
        std::int32_t m_columns = 1;
    };

    class Card : public Container {
    public:
        Card() : Container(Direction::Vertical) { m_style.radius = 8; }
        void SetElevation(std::int32_t elevation) { m_elevation = elevation; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Card& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Elevation(std::int32_t value) {
                m_self.SetElevation(value);
                return *this;
            }
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
        private:
            Card& m_self;
        };
    private:
        std::int32_t m_elevation = 1;
        bool m_hovered = false;
    };

    class Expander : public Container {
    public:
        Expander() : Container(Direction::Vertical) {}
        void SetTitle(core::StringView title) { m_title.Assign(title); }
        [[nodiscard]] core::StringView Title() const { return m_title.View(); }
        void SetExpanded(bool expanded) { m_expanded = expanded; }
        [[nodiscard]] bool Expanded() const { return m_expanded; }
        void Toggle() { m_expanded = !m_expanded; }
        void Arrange(gfx::Rect<std::int32_t> bounds) override;
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Expander& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Title(core::StringView title) {
                m_self.SetTitle(title);
                return *this;
            }
            Builder& Expanded(bool expanded = true) {
                m_self.SetExpanded(expanded);
                return *this;
            }
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
        private:
            Expander& m_self;
        };
    private:
        core::BasicText<96> m_title{};
        bool m_expanded = true;
    };

    // ========================================================================
    // TEXTE ET ACTIONS
    // ========================================================================

    class Label : public Widget {
    public:
        Label() = default;
        explicit Label(core::StringView text) { SetText(text); }
        void SetText(core::StringView text) { m_text.Assign(text); }
        [[nodiscard]] core::StringView Text() const { return m_text.View(); }
        [[nodiscard]] std::int32_t Scale() const { return m_scale; }
        void SetRole(Role role) { m_role = role; }
        void SetCentered(bool centered) { m_centered = centered; }
        void SetScale(std::int32_t scale) { m_scale = scale < 1 ? 1 : scale; }
        void SetBold(bool bold) override { m_bold = bold; }
        void SetFontSize(std::int32_t pixels) override {
            m_scale = (pixels + 15) / 16;
            if (m_scale < 1) m_scale = 1;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Label& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Text(core::StringView text) {
                m_self.SetText(text);
                return *this;
            }
            Builder& Role(Role role) {
                m_self.SetRole(role);
                return *this;
            }
            Builder& Scale(std::int32_t scale) {
                m_self.SetScale(scale);
                return *this;
            }
            Builder& Center() {
                m_self.SetCentered(true);
                return *this;
            }
        private:
            Label& m_self;
    };
    private:
        [[nodiscard]] gfx::Color ColorFor(const Theme& theme) const;
        core::BasicText<384> m_text{};
        Role m_role = Role::Normal;
        bool m_centered = false;
        bool m_bold = false;
        std::int32_t m_scale = 1;
    };

    class Button : public Widget {
    public:
        using Callback = void (*)(void* context);
        Button() { m_focusable = true; }
        explicit Button(core::StringView text) : Button() { SetText(text); }
        void SetText(core::StringView text) { m_text.Assign(text); }
        [[nodiscard]] core::StringView Text() const { return m_text.View(); }
        void SetCallback(Callback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void SetPrimary(bool primary) { m_primary = primary; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        void SetFocus(bool focused) override;
        [[nodiscard]] bool Hovered() const { return m_hovered; }
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Button& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Text(core::StringView text) {
                m_self.SetText(text);
                return *this;
            }
            Builder& Primary(bool primary = true) {
                m_self.SetPrimary(primary);
                return *this;
            }
            Builder& OnActivate(Button::Callback callback, void* context) {
                m_self.SetCallback(callback, context);
                return *this;
            }
            Builder& Align(Alignment alignment) {
                m_self.SetAlignment(alignment);
                return *this;
            }
        private:
            Button& m_self;
        };
    private:
        void Activate();
        core::BasicText<96> m_text{};
        Callback m_callback = nullptr;
        void* m_context = nullptr;
        bool m_hovered = false;
        bool m_pressed = false;
        bool m_primary = false;
    };

    class IconButton : public Button {
    public:
        enum class Icon : std::uint8_t {
            None, Back, Close, Menu, More, Plus, Minus, Play, Pause,
            Refresh, Trash, Check, Star, Theme, Home, Trophy, Language
        };
        void SetIcon(Icon icon) { m_icon = icon; }
        [[nodiscard]] Icon GetIcon() const { return m_icon; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(IconButton);
    private:
        Icon m_icon = Icon::None;
    };

    class Icon : public Widget {
    public:
        using Glyph = IconButton::Icon;
        void SetGlyph(Glyph glyph) { m_glyph = glyph; }
        void SetColor(gfx::Color color) { m_color = color; m_has_color = true; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Icon);
    private:
        Glyph m_glyph = Glyph::None;
        gfx::Color m_color{};
        bool m_has_color = false;
    };

    class Checkbox : public Widget {
    public:
        Checkbox() { m_focusable = true; }
        void SetLabel(core::StringView label) { m_label.Assign(label); }
        void SetChecked(bool checked) { m_checked = checked; }
        [[nodiscard]] bool Checked() const { return m_checked; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Checkbox& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Label(core::StringView label) {
                m_self.SetLabel(label);
                return *this;
            }
            Builder& Checked(bool checked = true) {
                m_self.SetChecked(checked);
                return *this;
            }
        private:
            Checkbox& m_self;
        };
    private:
        core::BasicText<96> m_label{};
        bool m_checked = false;
    };

    class Switch : public Widget {
    public:
        Switch() { m_focusable = true; }
        void SetLabel(core::StringView label) { m_label.Assign(label); }
        void SetOn(bool on) { m_on = on; }
        [[nodiscard]] bool IsOn() const { return m_on; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Switch& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Label(core::StringView label) {
                m_self.SetLabel(label);
                return *this;
            }
            Builder& On(bool on = true) {
                m_self.SetOn(on);
                return *this;
            }
        private:
            Switch& m_self;
        };
    private:
        core::BasicText<96> m_label{};
        bool m_on = false;
    };

    class Slider : public Widget {
    public:
        Slider() { m_focusable = true; }
        void SetRange(std::int32_t minimum, std::int32_t maximum);
        void SetValue(std::int32_t value);
        [[nodiscard]] std::int32_t Value() const { return m_value; }
        void SetStep(std::int32_t step) { m_step = step; }
        void SetOrientation(Orientation orientation) { m_orientation = orientation; }
        void SetCallback(void (*callback)(void*, std::int32_t), void* context) {
            m_callback = callback;
            m_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Slider& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Range(std::int32_t minimum, std::int32_t maximum) {
                m_self.SetRange(minimum, maximum);
                return *this;
            }
            Builder& Value(std::int32_t value) {
                m_self.SetValue(value);
                return *this;
            }
            Builder& Step(std::int32_t step) {
                m_self.SetStep(step);
                return *this;
            }
        private:
            Slider& m_self;
        };
    private:
        std::int32_t m_minimum = 0;
        std::int32_t m_maximum = 100;
        std::int32_t m_value = 0;
        std::int32_t m_step = 1;
        Orientation m_orientation = Orientation::Horizontal;
        void (*m_callback)(void*, std::int32_t) = nullptr;
        void* m_context = nullptr;
        bool m_dragging = false;
    };

    class TextInput : public Widget {
    public:
        using SubmitCallback = void (*)(void* context, core::StringView value);
        TextInput() { m_focusable = true; }
        void SetText(core::StringView text);
        [[nodiscard]] core::StringView Text() const { return m_text.View(); }
        void SetPlaceholder(core::StringView text) { m_placeholder.Assign(text); }
        void SetSubmitCallback(SubmitCallback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void SetPassword(bool password) { m_password = password; }
        void SetMaxLength(std::size_t length) { m_max_length = length; }
        void Clear();
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        void SetFocus(bool focused) override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(TextInput& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Text(core::StringView text) {
                m_self.SetText(text);
                return *this;
            }
            Builder& Placeholder(core::StringView text) {
                m_self.SetPlaceholder(text);
                return *this;
            }
            Builder& Password(bool password = true) {
                m_self.SetPassword(password);
                return *this;
            }
            Builder& OnSubmit(TextInput::SubmitCallback callback, void* context) {
                m_self.SetSubmitCallback(callback, context);
                return *this;
            }
        private:
            TextInput& m_self;
        };
    private:
        core::BasicText<192> m_text{};
        core::BasicText<96> m_placeholder{};
        SubmitCallback m_callback = nullptr;
        void* m_context = nullptr;
        std::size_t m_cursor = 0;
        std::size_t m_max_length = 191;
        bool m_password = false;
    };

    class Toggle : public Widget {
    public:
        Toggle() { m_focusable = true; }
        void SetStates(const core::StringView* labels, std::size_t count);
        void SetIndex(std::int32_t index);
        [[nodiscard]] std::int32_t Index() const { return m_index; }
        [[nodiscard]] std::size_t Count() const { return m_count; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Toggle& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Index(std::int32_t index) {
                m_self.SetIndex(index);
                return *this;
            }
        private:
            Toggle& m_self;
        };
    private:
        core::BasicText<32> m_states[4]{};
        std::size_t m_count = 0;
        std::int32_t m_index = 0;
    };

    class RadioButton : public Checkbox {
    public:
        void SetGroup(core::StringView group) { m_group.Assign(group); }
        [[nodiscard]] core::StringView Group() const { return m_group.View(); }
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(RadioButton& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Label(core::StringView label) {
                m_self.SetLabel(label);
                return *this;
            }
            Builder& Group(core::StringView group) {
                m_self.SetGroup(group);
                return *this;
            }
            Builder& Checked(bool checked = true) {
                m_self.SetChecked(checked);
                return *this;
            }
        private:
            RadioButton& m_self;
        };
    private:
        core::BasicText<48> m_group{};
    };

    /// Ligne horizontale de separation, epaisseur 1 px par defaut.
    class SeparatorWidget : public Widget {
    public:
        SeparatorWidget() {
            m_style.preferred_height = 1;
            m_style.min_height = 1;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override {
            if (!m_visible) return;
            canvas.FillRect(m_bounds, theme.palette.border);
        }
        [[nodiscard]] gfx::Size<std::int32_t> Measure(
            gfx::Size<std::int32_t> available) const override {
            return gfx::Size<std::int32_t>{available.width, 1};
        }
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(SeparatorWidget& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme) {}
        };
    };

    class SpacerWidget : public Widget {
    public:
        void Draw(gfx::Canvas&, const Theme&) override {}
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(SpacerWidget& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme) {}
        };
    };

    class ProgressBar : public Widget {
    public:
        void SetValue(std::uint32_t value) { m_value = value > 100 ? 100 : value; }
        [[nodiscard]] std::uint32_t Value() const { return m_value; }
        void SetOrientation(Orientation orientation) { m_orientation = orientation; }
        void SetShowText(bool show) { m_show_text = show; }
        void SetIndeterminate(bool indeterminate) { m_indeterminate = indeterminate; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(ProgressBar& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Value(std::uint32_t value) {
                m_self.SetValue(value);
                return *this;
            }
            Builder& ShowText(bool show = true) {
                m_self.SetShowText(show);
                return *this;
            }
        private:
            ProgressBar& m_self;
        };
    private:
        std::uint32_t m_value = 0;
        Orientation m_orientation = Orientation::Horizontal;
        bool m_show_text = false;
        bool m_indeterminate = false;
    };

    class ScrollBar : public Widget {
    public:
        void SetValue(std::int32_t value) { m_value = value; }
        [[nodiscard]] std::int32_t Value() const { return m_value; }
        void SetPageRatio(std::int32_t ratio) { m_page_ratio = ratio; }
        void SetOrientation(Orientation orientation) { m_orientation = orientation; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(ScrollBar);
    private:
        std::int32_t m_value = 0;
        std::int32_t m_page_ratio = 300;
        Orientation m_orientation = Orientation::Vertical;
    };

    class Digits : public Widget {
    public:
        void SetFormat(core::StringView format) { m_format.Assign(format); }
        void SetText(core::StringView text) { m_text.Assign(text); }
        void SetInt(std::int64_t value);
        void SetMilli(std::int32_t value);
        void SetScroll(bool) {}
        void SetAutoPoint(bool) {}
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Digits);
    private:
        core::BasicText<32> m_format{"----"};
        core::BasicText<32> m_text{};
    };

    class ListView : public Widget {
    public:
        static constexpr std::size_t MAX_ITEMS = 32;
        using SelectionCallback = void (*)(void* context, std::size_t index,
                                           core::StringView value);
        ListView() { m_focusable = true; }
        bool AddItem(core::StringView text);
        void Clear();
        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] std::size_t Selected() const { return m_selected; }
        void SetSelectionCallback(SelectionCallback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void SetScroll(std::int32_t offset) { m_scroll = offset; }
        [[nodiscard]] std::int32_t Scroll() const { return m_scroll; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(ListView& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Add(core::StringView item) {
                (void)m_self.AddItem(item);
                return *this;
            }
            Builder& OnSelect(ListView::SelectionCallback callback, void* context) {
                m_self.SetSelectionCallback(callback, context);
                return *this;
            }
        private:
            ListView& m_self;
        };
    private:
        [[nodiscard]] std::size_t VisibleRows() const;
        void EnsureSelectionVisible();
        core::BasicText<96> m_items[MAX_ITEMS]{};
        std::size_t m_count = 0;
        std::size_t m_selected = 0;
        std::int32_t m_scroll = 0;
        SelectionCallback m_callback = nullptr;
        void* m_context = nullptr;
    };

    using List = ListView;

    // ========================================================================
    // WIDGETS AVANCES
    // ========================================================================

    class Tree : public Widget {
    public:
        static constexpr std::size_t MAX_ITEMS = 32;
        Tree() { m_focusable = true; }
        std::uint32_t AddItem(std::uint32_t parent, core::StringView text);
        void Clear();
        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] core::StringView TextAt(std::size_t index) const;
        void SetExpanded(std::size_t index, bool expanded);
        [[nodiscard]] bool Expanded(std::size_t index) const;
        void SetSelected(std::size_t index) { m_selected = index; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Tree);
    private:
        struct Item {
            core::BasicText<72> text{};
            std::uint16_t parent = 0xFFFF;
            std::uint8_t depth = 0;
            bool expanded = true;
        };
        Item m_items[MAX_ITEMS]{};
        std::size_t m_count = 0;
        std::size_t m_selected = 0;
        std::int32_t m_scroll = 0;
    };

    class MenuBar : public Widget {
    public:
        static constexpr std::size_t MAX_MENUS = 6;
        static constexpr std::size_t MAX_ITEMS = 16;
        MenuBar() { m_focusable = true; }
        std::uint32_t AddMenu(core::StringView title);
        std::uint32_t AddItem(std::uint32_t menu, core::StringView text,
                              Button::Callback callback = nullptr,
                              void* context = nullptr);
        void Clear();
        [[nodiscard]] bool IsOpen() const { return m_open >= 0; }
        void Close() { m_open = -1; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(MenuBar);
    private:
        struct Item {
            core::BasicText<48> text{};
            Button::Callback callback = nullptr;
            void* context = nullptr;
        };
        struct Menu {
            core::BasicText<32> title{};
            Item items[MAX_ITEMS]{};
            std::size_t count = 0;
        };
        Menu m_menus[MAX_MENUS]{};
        std::size_t m_count = 0;
        std::int32_t m_open = -1;
    };

    class WindowHeader : public Widget {
    public:
        void SetTitle(core::StringView title) { m_title.Assign(title); }
        [[nodiscard]] core::StringView Title() const { return m_title.View(); }
        void SetIcon(core::StringView icon) { m_icon.Assign(icon); }
        void SetTitleAlign(Alignment align) { m_title_align = align; }
        void SetSystemButtons(bool visible) { m_system_buttons = visible; }
        void SetCloseCallback(Widget::Action callback, void* context) {
            m_close = callback;
            m_close_context = context;
        }
        void SetMinimizeCallback(Widget::Action callback, void* context) {
            m_minimize = callback;
            m_minimize_context = context;
        }
        void SetMaximizeCallback(Widget::Action callback, void* context) {
            m_maximize = callback;
            m_maximize_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(WindowHeader);
    private:
        core::BasicText<96> m_title{};
        core::BasicText<32> m_icon{};
        Alignment m_title_align = Alignment::Start;
        bool m_system_buttons = true;
        Widget::Action m_close = nullptr;
        void* m_close_context = nullptr;
        Widget::Action m_minimize = nullptr;
        void* m_minimize_context = nullptr;
        Widget::Action m_maximize = nullptr;
        void* m_maximize_context = nullptr;
    };

    class AppBar : public Widget {
    public:
        enum class BackMode : std::uint8_t { Auto, Always, Never };
        void SetTitle(core::StringView title) { m_title.Assign(title); }
        void SetBackMode(BackMode mode) { m_back = mode; }
        void SetOnBack(Widget::Action callback, void* context) {
            m_on_back = callback;
            m_back_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(AppBar);
    private:
        core::BasicText<96> m_title{};
        BackMode m_back = BackMode::Auto;
        Widget::Action m_on_back = nullptr;
        void* m_back_context = nullptr;
    };

    class TabBar : public Widget {
    public:
        static constexpr std::size_t MAX_TABS = 12;
        using CloseCallback = void (*)(void* context, std::int32_t index);
        TabBar() { m_focusable = true; }
        std::int32_t AddTab(core::StringView text);
        void Clear();
        [[nodiscard]] std::int32_t Selected() const { return m_selected; }
        void SetSelected(std::int32_t index);
        void SetText(std::int32_t index, core::StringView text);
        void SetModified(std::int32_t index, bool modified);
        void SetClosable(bool closable, CloseCallback callback = nullptr,
                         void* context = nullptr);
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(TabBar);
    private:
        struct Tab {
            core::BasicText<64> text{};
            bool modified = false;
        };
        Tab m_tabs[MAX_TABS]{};
        std::size_t m_count = 0;
        std::int32_t m_selected = 0;
        bool m_closable = false;
        CloseCallback m_close = nullptr;
        void* m_close_context = nullptr;
    };

    class Chips : public Widget {
    public:
        static constexpr std::size_t MAX_CHIPS = 12;
        std::int32_t Add(core::StringView text);
        void Clear();
        void SetMulti(bool multi) { m_multi = multi; }
        void SetSingleLine(bool single) { m_single_line = single; }
        void SetSelected(std::int32_t index, bool selected);
        [[nodiscard]] bool IsSelected(std::int32_t index) const;
        [[nodiscard]] std::int32_t SelectedIndex() const { return m_selected; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Chips);
    private:
        struct Chip {
            core::BasicText<40> text{};
            bool selected = false;
        };
        Chip m_chips[MAX_CHIPS]{};
        std::size_t m_count = 0;
        std::int32_t m_selected = -1;
        bool m_multi = false;
        bool m_single_line = false;
    };

    class PathBar : public Widget {
    public:
        using Callback = void (*)(void* context, core::StringView path);
        void SetPath(core::StringView path) { m_path.Assign(path); }
        [[nodiscard]] core::StringView Path() const { return m_path.View(); }
        void SetCallback(Callback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(PathBar);
    private:
        core::BasicText<256> m_path{"/"};
        Callback m_callback = nullptr;
        void* m_context = nullptr;
    };

    class Table : public Widget {
    public:
        static constexpr std::size_t MAX_ROWS = 16;
        static constexpr std::size_t MAX_COLUMNS = 6;
        void SetColumns(const core::StringView* headers, std::size_t count);
        std::int32_t AddRow(const core::StringView* cells, std::size_t count);
        void Clear();
        void SetSelectable(bool selectable) { m_selectable = selectable; }
        void SetSelected(std::int32_t row) { m_selected = row; }
        [[nodiscard]] std::int32_t Selected() const { return m_selected; }
        [[nodiscard]] std::size_t RowCount() const { return m_row_count; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Table);
    private:
        core::BasicText<32> m_headers[MAX_COLUMNS]{};
        core::BasicText<64> m_cells[MAX_ROWS][MAX_COLUMNS]{};
        std::size_t m_columns = 0;
        std::size_t m_row_count = 0;
        bool m_selectable = false;
        std::int32_t m_selected = -1;
    };

    class ItemView : public Widget {
    public:
        using InfoFn = void (*)(void* context, std::size_t index, core::BasicText<96>& title,
                                core::BasicText<64>& subtitle);
        ItemView() { m_focusable = true; }
        void SetMode(ItemViewMode mode) { m_mode = mode; }
        void SetCount(std::size_t count) { m_count = count; }
        void SetSource(InfoFn source, void* context) {
            m_source = source;
            m_source_context = context;
        }
        void SetSelected(std::size_t index, bool selected);
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(ItemView);
    private:
        InfoFn m_source = nullptr;
        void* m_source_context = nullptr;
        ItemViewMode m_mode = ItemViewMode::List;
        std::size_t m_count = 0;
        std::size_t m_selected = 0;
        std::int32_t m_scroll = 0;
    };

    class PopupMenu : public Widget {
    public:
        struct Item {
            core::BasicText<64> text{};
            bool separator = false;
        };
        static constexpr std::size_t MAX_ITEMS = 12;
        void Add(core::StringView text);
        void AddSeparator();
        void Clear() { m_count = 0; }
        void Show(gfx::Point<std::int32_t> position) {
            m_position = position;
            m_open = true;
        }
        void Close() { m_open = false; }
        [[nodiscard]] bool IsOpen() const { return m_open; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        AURA_DEFAULT_WIDGET_BUILDER(PopupMenu);
    private:
        Item m_items[MAX_ITEMS]{};
        std::size_t m_count = 0;
        gfx::Point<std::int32_t> m_position{};
        bool m_open = false;
    };

    class Dialog : public Widget {
    public:
        using CloseCallback = void (*)(void* context, std::int32_t button);
        void Show(core::StringView title, core::StringView message);
        void Close();
        [[nodiscard]] bool IsOpen() const { return m_open; }
        void SetButtons(const core::StringView* labels, std::size_t count);
        void SetCloseCallback(CloseCallback callback, void* context) {
            m_callback = callback;
            m_close_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        AURA_DEFAULT_WIDGET_BUILDER(Dialog);
    private:
        core::BasicText<96> m_title{};
        core::BasicText<256> m_message{};
        core::BasicText<32> m_buttons[4]{};
        std::size_t m_button_count = 0;
        bool m_open = false;
        CloseCallback m_callback = nullptr;
        void* m_close_context = nullptr;
    };

    class Toast : public Widget {
    public:
        void Show(core::StringView text) {
            m_text.Assign(text);
            m_visible_toast = true;
        }
        void Hide() { m_visible_toast = false; }
        [[nodiscard]] bool IsVisibleToast() const { return m_visible_toast; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(Toast);
    private:
        core::BasicText<192> m_text{};
        bool m_visible_toast = false;
    };

    class MiniPlayer : public Widget {
    public:
        void SetMedia(core::StringView title, core::StringView subtitle, bool playing);
        void SetProgress(std::int32_t progress) { m_progress = progress; }
        void ShowPlayer(bool visible = true) { m_visible_player = visible; }
        [[nodiscard]] bool IsPlayerVisible() const { return m_visible_player; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(MiniPlayer);
    private:
        core::BasicText<64> m_title{};
        core::BasicText<64> m_subtitle{};
        std::int32_t m_progress = 0;
        bool m_playing = false;
        bool m_visible_player = false;
    };

    class Ring : public Widget {
    public:
        void SetValue(std::int32_t value) { m_value = value < 0 ? 0 : (value > 1000 ? 1000 : value); }
        [[nodiscard]] std::int32_t Value() const { return m_value; }
        void SetText(core::StringView title, core::StringView subtitle);
        void SetThickness(std::int32_t thickness) { m_thickness = thickness; }
        void SetColor(gfx::Color color) { m_color = color; m_has_color = true; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(Ring);
    private:
        std::int32_t m_value = 0;
        std::int32_t m_thickness = 6;
        gfx::Color m_color{};
        bool m_has_color = false;
        core::BasicText<32> m_title{};
        core::BasicText<48> m_subtitle{};
    };

    class CanvasWidget : public Widget {
    public:
        using DrawFn = void (*)(gfx::Canvas& canvas, gfx::Rect<std::int32_t> bounds,
                                const Theme& theme, void* context);
        using EventFn = bool (*)(const Event& event, void* context);
        void SetCallbacks(DrawFn draw, EventFn event, void* context) {
            m_draw = draw;
            m_event = event;
            m_context = context;
        }
        void SetLogicalSize(std::int32_t width, std::int32_t height) {
            m_logical_width = width;
            m_logical_height = height;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        AURA_DEFAULT_WIDGET_BUILDER(CanvasWidget);
    private:
        DrawFn m_draw = nullptr;
        EventFn m_event = nullptr;
        void* m_context = nullptr;
        std::int32_t m_logical_width = 0;
        std::int32_t m_logical_height = 0;
    };

    /// Vue de contenu dessine par un callback applicatif, avec clip au widget.
    /// Permet d'inserer un rendu personnalise dans un arbre de builders sans
    /// renoncer aux mesures et a la disposition dynamique.
    class CanvasView : public Widget {
    public:
        using DrawFn = void (*)(void* context, gfx::Canvas& canvas,
                                gfx::Rect<std::int32_t> bounds, const Theme& theme);
        using EventFn = bool (*)(void* context, const Event& event);

        void SetDrawCallback(DrawFn callback, void* context) {
            m_draw = callback;
            m_draw_context = context;
        }
        void SetEventCallback(EventFn callback, void* context) {
            m_event = callback;
            m_event_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override {
            return m_event != nullptr ? m_event(m_event_context, event) : false;
        }
        [[nodiscard]] gfx::Size<std::int32_t> Measure(
            gfx::Size<std::int32_t> available) const override {
            (void)available;
            return gfx::Size<std::int32_t>{0, 0};
        }

        class Builder : public ::aura::ui::Builder {
        public:
            Builder(CanvasView& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Draw(CanvasView::DrawFn callback, void* context) {
                m_self.SetDrawCallback(callback, context);
                return *this;
            }
            Builder& Event(CanvasView::EventFn callback, void* context) {
                m_self.SetEventCallback(callback, context);
                return *this;
            }
        private:
            CanvasView& m_self;
        };

    private:
        DrawFn m_draw = nullptr;
        void* m_draw_context = nullptr;
        EventFn m_event = nullptr;
        void* m_event_context = nullptr;
    };

    /// Vue d'une surface applicative XRGB8888, avec routage des evenements.
    class SurfaceView : public Widget {
    public:
        using EventFn = bool (*)(void* context, const Event& event);

        void SetSurface(const std::uint32_t* pixels, std::int32_t width,
                        std::int32_t height) {
            m_pixels = pixels;
            m_surface_width = width;
            m_surface_height = height;
        }
        void SetDrawSequence(const std::uint32_t* sequence) {
            m_sequence = sequence;
        }
        void SetEventCallback(EventFn callback, void* context) {
            m_event = callback;
            m_event_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override {
            return m_event != nullptr ? m_event(m_event_context, event) : false;
        }
    private:
        const std::uint32_t* m_pixels = nullptr;
        std::int32_t m_surface_width = 0;
        std::int32_t m_surface_height = 0;
        const std::uint32_t* m_sequence = nullptr;
        EventFn m_event = nullptr;
        void* m_event_context = nullptr;
        AURA_DEFAULT_WIDGET_BUILDER(SurfaceView);
    };

    class TextView : public Widget {
    public:
        TextView() { m_focusable = true; }
        void SetText(core::StringView text) { m_text.Assign(text); }
        [[nodiscard]] core::StringView Text() const { return m_text.View(); }
        void SetLineNumbers(bool on) { m_line_numbers = on; }
        void SetWrap(bool wrap) { m_wrap = wrap; }
        void SetZoom(std::int32_t zoom) { m_zoom = zoom < 50 ? 50 : zoom; }
        void GotoLine(std::size_t line);
        [[nodiscard]] std::size_t TopLine() const { return m_top_line; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
    protected:
        core::BasicText<4096> m_text{};
        std::size_t m_top_line = 0;
        bool m_line_numbers = true;
        bool m_wrap = false;
        std::int32_t m_zoom = 100;
    
    public:

        AURA_DEFAULT_WIDGET_BUILDER(TextView);

};

    class CodeEdit : public TextView {
    public:
        CodeEdit() { m_line_numbers = true; }
        bool SetText(core::StringView text) {
            m_text.Assign(text);
            return true;
        }
        [[nodiscard]] bool IsModified() const { return m_modified; }
        void SetReadOnly(bool read_only) { m_read_only = read_only; }
        void SetLanguage(core::StringView language) { m_language.Assign(language); }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        AURA_DEFAULT_WIDGET_BUILDER(CodeEdit);
    private:
        core::BasicText<24> m_language{};
        bool m_modified = false;
        bool m_read_only = false;
    };

    class HexView : public Widget {
    public:
        static constexpr std::size_t MAX_BYTES = 512;
        void SetData(const void* data, std::size_t length);
        void SetBase(std::uint64_t base) { m_base = base; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(HexView);
    private:
        std::uint8_t m_data[MAX_BYTES]{};
        std::size_t m_length = 0;
        std::uint64_t m_base = 0;
        std::size_t m_cursor = 0;
    };

    class MdView : public TextView {
    public:
        void SetMarkdown(core::StringView source) { m_text.Assign(source); }
        [[nodiscard]] std::size_t HeadingCount() const { return m_headings; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(MdView);
    private:
        std::size_t m_headings = 0;
    };

    class DocView : public Widget {
    public:
        void SetPages(std::int32_t count) { m_pages = count < 0 ? 0 : count; }
        [[nodiscard]] std::int32_t PageCount() const { return m_pages; }
        void SetZoom(std::int32_t zoom) { m_zoom = zoom < 50 ? 50 : zoom; }
        [[nodiscard]] std::int32_t Zoom() const { return m_zoom; }
        void GoTo(std::int32_t page) {
            m_current = page < 0 ? 0 : (page >= m_pages ? m_pages - 1 : page);
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(DocView);
    private:
        std::int32_t m_pages = 0;
        std::int32_t m_current = 0;
        std::int32_t m_zoom = 100;
    };

    class ImageView : public Widget {
    public:
        enum class State : std::uint8_t { Empty, Loading, Ready, Error };
        void Load(core::StringView path) {
            m_path.Assign(path);
            m_state = path.Empty() ? State::Empty : State::Error;
        }
        [[nodiscard]] State GetState() const { return m_state; }
        void Fit() { m_scale = 1; }
        void SetScale(std::int32_t scale) { m_scale = scale < 10 ? 10 : scale; }
        void Rotate(std::int32_t quarters) { m_rotation = quarters & 3; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(ImageView);
    private:
        core::BasicText<128> m_path{};
        State m_state = State::Empty;
        std::int32_t m_scale = 100;
        std::int32_t m_rotation = 0;
    };

    class Image : public Widget {
    public:
        void SetFile(core::StringView path) { m_path.Assign(path); }
        void SetFit(ImageFit fit) { m_fit = fit; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Image);
    private:
        core::BasicText<128> m_path{};
        ImageFit m_fit = ImageFit::Contain;
    };

    class Page : public Container {
    public:
        Page() : Container(Direction::Vertical) {}
    
    public:

        AURA_DEFAULT_WIDGET_BUILDER(Page);

};

    class Navigator : public Widget {
    public:
        static constexpr std::size_t MAX_PAGES = 8;
        Navigator() { m_focusable = true; }
        bool Push(Page& page);
        bool Pop();
        void PopToRoot() { m_depth = m_depth == 0 ? 0 : 1; }
        [[nodiscard]] std::size_t Depth() const { return m_depth; }
        [[nodiscard]] Page* Current() const {
            return m_depth == 0 ? nullptr : m_pages[m_depth - 1];
        }
        void Arrange(gfx::Rect<std::int32_t> bounds) override;
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        AURA_DEFAULT_WIDGET_BUILDER(Navigator);
    private:
        Page* m_pages[MAX_PAGES]{};
        std::size_t m_depth = 0;
    };

    class RemoteView : public Widget {
    public:
        enum class Status : std::uint8_t { Empty, Connecting, Connected, Error };
        void SetStatus(Status status) { m_status = status; }
        void SetStatusText(core::StringView text) { m_text.Assign(text); }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(RemoteView);
    private:
        Status m_status = Status::Empty;
        core::BasicText<96> m_text{};
    };

} /* namespace aura::ui */
