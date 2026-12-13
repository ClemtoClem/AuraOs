#pragma once

/**
 * @file factory.hpp
 * @brief Composition arborescente a la HTML et identifiants stables.
 *
 * `Ui` possede une arene fixe et attribue un WidgetId a chaque widget cree.
 * `NodeBuilder` est copiable (indispensable pour initializer_list) et permet
 * d'ecrire un arbre declaratif :
 *
 *   ui.Root(Box().Children({
 *       Text("Titre").Bold().FontSize(24),
 *       Separator(),
 *       Button("Valider").OnClick(...),
 *   }));
 */

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <new>
#include <utility>

#include "lib/text.hpp"
#include "gfx/color.hpp"
#include "gfx/geometry.hpp"
#include "ui/css.hpp"
#include "ui/event.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"
#include "ui/widgets.hpp"

namespace aura::ui {

    class Arena {
    public:
        Arena(void* memory, std::size_t size) noexcept
            : m_memory(static_cast<unsigned char*>(memory)), m_size(size) {}

        void* Allocate(std::size_t size, std::size_t alignment) noexcept {
            if (alignment == 0) alignment = 1;
            const std::size_t mask = alignment - 1;
            const std::size_t aligned = (m_offset + mask) & ~mask;
            if (aligned + size > m_size) return nullptr;
            void* result = m_memory + aligned;
            m_offset = aligned + size;
            return result;
        }

        void Reset() noexcept { m_offset = 0; }
        [[nodiscard]] std::size_t Used() const noexcept { return m_offset; }
        [[nodiscard]] std::size_t Capacity() const noexcept { return m_size; }

    private:
        unsigned char* m_memory;
        std::size_t m_size;
        std::size_t m_offset = 0;
    };

    class NodeBuilder;

    class Ui {
    public:
        Ui(void* storage, std::size_t size, const Theme& theme = Theme::Dark());
        ~Ui();

        Ui(const Ui&) = delete;
        Ui& operator=(const Ui&) = delete;

        template <typename W, typename... Args>
        W& Create(Args&&... args) {
            void* memory = m_arena.Allocate(sizeof(W), alignof(W));
            if (memory == nullptr) {
                // Reserve d'urgence : en cas d'arene pleine, on degrade
                // proprement au lieu de dereferencer nullptr.
                alignas(W) static unsigned char fallback[sizeof(W)]{};
                memory = fallback;
                m_overflow = true;
            }
            W* widget = new (memory) W(std::forward<Args>(args)...);
            widget->SetId(NextId());
            Register(*widget);
            return *widget;
        }

        void Root(NodeBuilder root);
        void Update();
        void Render(gfx::Canvas& canvas);
        /// Dispose et dessine l'arbre dans `area` (un ecran parmi plusieurs).
        void Render(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area);
        bool Handle(const Event& event);

        [[nodiscard]] Widget* Find(WidgetId id) const;
        [[nodiscard]] Widget& RootWidget() { return *m_root; }
        [[nodiscard]] const Theme& GetTheme() const { return m_theme; }
        void SetTheme(const Theme& theme) { m_theme = theme; }
        [[nodiscard]] bool Overflowed() const { return m_overflow; }

        void Reset();
        [[nodiscard]] std::uint32_t NextId() { return ++m_next_id; }
        [[nodiscard]] Arena& Memory() { return m_arena; }

    private:
        void Register(Widget& widget);

        Arena m_arena;
        Theme m_theme;
        Widget* m_root = nullptr;
        std::uint32_t m_next_id = 0;
        bool m_overflow = false;

        static constexpr std::size_t MAX_REGISTRY = 256;
        Widget* m_registry[MAX_REGISTRY]{};
        std::size_t m_registry_count = 0;
    };

    /**
     * Designe l'interface qui recoit les widgets crees par `factory::*`.
     *
     * Les fonctions de fabrique n'ont pas de parametre `Ui&` : elles visent
     * l'interface « courante ». Plusieurs applications tournent pourtant en
     * parallele ; sans cette portee, une application qui construit son arbre
     * pendant qu'une autre vient de creer son `Ui` allouait ses widgets dans
     * l'arene de la seconde. La portee prend un verrou global et rend
     * l'interface courante explicite pour toute la duree de la construction.
     */
    class BuildScope {
    public:
        explicit BuildScope(Ui& ui);
        ~BuildScope();
        BuildScope(const BuildScope&) = delete;
        BuildScope& operator=(const BuildScope&) = delete;

    private:
        Ui* m_previous;
    };

    class NodeBuilder {
    public:
        NodeBuilder(Widget& widget, Ui& ui) : m_widget(&widget), m_ui(&ui) {}
        NodeBuilder(const NodeBuilder&) = default;
        NodeBuilder& operator=(const NodeBuilder&) = default;

        [[nodiscard]] Widget& Target() { return *m_widget; }
        [[nodiscard]] const Widget& Target() const { return *m_widget; }
        [[nodiscard]] Ui& Context() { return *m_ui; }

        NodeBuilder& Id(WidgetId id) {
            m_widget->SetId(id);
            return *this;
        }
        NodeBuilder& Name(aura::kernel::lib::StringView name) {
            m_widget->SetName(name);
            return *this;
        }
        NodeBuilder& Class(aura::kernel::lib::StringView name) {
            m_widget->SetName(name);
            return *this;
        }

        NodeBuilder& Width(Dimension width) {
            m_widget->SetWidth(width);
            return *this;
        }
        NodeBuilder& Width(std::int32_t pixels) {
            return Width(Dimension::Px(pixels));
        }
        NodeBuilder& Height(Dimension height) {
            m_widget->SetHeight(height);
            return *this;
        }
        NodeBuilder& Height(std::int32_t pixels) {
            return Height(Dimension::Px(pixels));
        }
        NodeBuilder& Size(std::int32_t width, std::int32_t height) {
            m_widget->SetPreferredWidth(width);
            m_widget->SetPreferredHeight(height);
            return *this;
        }
        NodeBuilder& Padding(std::int32_t value) {
            m_widget->SetPadding(value);
            return *this;
        }
        NodeBuilder& Margin(std::int32_t value) {
            m_widget->SetMargin(value);
            return *this;
        }
        NodeBuilder& Gap(std::int32_t value) {
            m_widget->SetGap(value);
            return *this;
        }
        NodeBuilder& Flex(std::int32_t value) {
            m_widget->SetFlex(value);
            return *this;
        }
        NodeBuilder& Grow(std::int32_t value = 1) {
            m_widget->SetFlexGrow(value);
            return *this;
        }
        NodeBuilder& Shrink(std::int32_t value = 1) {
            m_widget->SetFlexShrink(value);
            return *this;
        }
        NodeBuilder& MinWidth(std::int32_t value) {
            m_widget->SetMinWidth(value);
            return *this;
        }
        NodeBuilder& MinHeight(std::int32_t value) {
            m_widget->SetMinHeight(value);
            return *this;
        }
        NodeBuilder& MaxWidth(std::int32_t value) {
            m_widget->SetMaxWidth(value);
            return *this;
        }
        NodeBuilder& MaxHeight(std::int32_t value) {
            m_widget->SetMaxHeight(value);
            return *this;
        }
        NodeBuilder& Position(::aura::ui::Position value) {
            m_widget->SetPosition(value);
            return *this;
        }
        NodeBuilder& Anchor(::aura::ui::Anchor value) {
            m_widget->SetAnchor(value);
            return *this;
        }
        NodeBuilder& Absolute(
            ::aura::ui::Anchor anchor = ::aura::ui::Anchor::None) {
            m_widget->SetPosition(::aura::ui::Position::Absolute);
            m_widget->SetAnchor(anchor);
            return *this;
        }
        NodeBuilder& Center() {
            m_widget->SetAnchor(::aura::ui::Anchor::Center);
            return *this;
        }
        NodeBuilder& X(Dimension x) {
            m_widget->SetPositionX(x);
            return *this;
        }
        NodeBuilder& Y(Dimension y) {
            m_widget->SetPositionY(y);
            return *this;
        }
        NodeBuilder& Justify(Justify value) {
            m_widget->SetJustify(value);
            return *this;
        }
        NodeBuilder& AlignItems(Align value) {
            m_widget->SetAlignItems(value);
            return *this;
        }
        NodeBuilder& AlignSelf(Align value) {
            m_widget->SetAlignSelf(value);
            return *this;
        }
        NodeBuilder& Overflow(Overflow value) {
            m_widget->SetOverflow(value);
            return *this;
        }
        NodeBuilder& Shadow(::aura::ui::Shadow value) {
            m_widget->SetShadow(value);
            return *this;
        }
        NodeBuilder& Bold(bool bold = true) {
            m_widget->SetBold(bold);
            return *this;
        }
        NodeBuilder& FontSize(std::int32_t pixels) {
            WidgetStyle& style = m_widget->MutableStyle();
            style.font_size = Dimension::Px(pixels);
            style.flags |= static_cast<std::uint64_t>(StyleFlag::FontSize);
            m_widget->SetFontSize(pixels);
            return *this;
        }
        NodeBuilder& Background(gfx::Color color) {
            m_widget->SetBackground(color);
            return *this;
        }
        NodeBuilder& Foreground(gfx::Color color) {
            m_widget->SetForeground(color);
            return *this;
        }
        NodeBuilder& Accent(gfx::Color color) {
            m_widget->SetAccent(color);
            return *this;
        }
        NodeBuilder& Border(gfx::Color color, std::int32_t thickness = 1) {
            m_widget->SetBorder(color, thickness);
            return *this;
        }
        NodeBuilder& Radius(std::int32_t radius) {
            m_widget->SetRadius(radius);
            return *this;
        }
        NodeBuilder& Visible(bool visible = true) {
            m_widget->SetVisible(visible);
            return *this;
        }
        NodeBuilder& Enabled(bool enabled = true) {
            m_widget->SetEnabled(enabled);
            return *this;
        }
        NodeBuilder& OnClick(Widget::Action action, void* context = nullptr) {
            m_widget->SetOnClick(action, context);
            return *this;
        }
        NodeBuilder& OnChange(Widget::Action action, void* context = nullptr) {
            m_widget->SetOnChange(action, context);
            return *this;
        }
        /// A utiliser sur un Button ; aucun autre widget n'a cette propriete.
        NodeBuilder& Primary(bool primary = true) {
            static_cast<::aura::ui::Button*>(m_widget)->SetPrimary(primary);
            return *this;
        }
        /// A utiliser sur un Button : pictogramme et style discret.
        NodeBuilder& Icon(Glyph glyph) {
            static_cast<::aura::ui::Button*>(m_widget)->SetGlyph(glyph);
            return *this;
        }
        NodeBuilder& Flat(bool flat = true) {
            static_cast<::aura::ui::Button*>(m_widget)->SetFlat(flat);
            return *this;
        }
        NodeBuilder& Ref(Widget*& output) {
            output = m_widget;
            return *this;
        }
        NodeBuilder& Ref(WidgetId& output) {
            output = m_widget->Id();
            return *this;
        }
        NodeBuilder& Add(NodeBuilder child) {
            m_widget->AddChild(*child.m_widget);
            return *this;
        }
        NodeBuilder& AddWidget(Widget& child) {
            m_widget->AddChild(child);
            return *this;
        }
        NodeBuilder& Children(std::initializer_list<NodeBuilder> children) {
            for (const NodeBuilder& child : children) {
                m_widget->AddChild(*child.m_widget);
            }
            return *this;
        }

    private:
        Widget* m_widget;
        Ui* m_ui;
    };

    namespace factory {
        NodeBuilder Box();
        NodeBuilder Row();
        NodeBuilder Column();
        NodeBuilder Panel();
        NodeBuilder Text(aura::kernel::lib::StringView text);
        NodeBuilder Button(aura::kernel::lib::StringView text);
        NodeBuilder Button(aura::kernel::lib::StringView text, aura::ui::Widget::Action onclick, void* context = nullptr);
        NodeBuilder Spacer();
        NodeBuilder Separator();
        NodeBuilder Canvas(CanvasView::DrawFn draw, CanvasView::EventFn event,
                           void* context);
    } /* namespace factory */

    // Raccourcis sans conflit de nom avec les classes de widgets.
    inline NodeBuilder Box() { return factory::Box(); }
    inline NodeBuilder Row() { return factory::Row(); }
    inline NodeBuilder Column() { return factory::Column(); }
    inline NodeBuilder Text(aura::kernel::lib::StringView text) { return factory::Text(text); }

    namespace literals {
        [[nodiscard]] constexpr Dimension operator""_px(unsigned long long value) {
            return Dimension::Px(static_cast<std::int32_t>(value));
        }
        [[nodiscard]] constexpr Dimension operator""_pw(unsigned long long value) {
            return Dimension::PctParentW(static_cast<std::int32_t>(value));
        }
        [[nodiscard]] constexpr Dimension operator""_ph(unsigned long long value) {
            return Dimension::PctParentH(static_cast<std::int32_t>(value));
        }
        [[nodiscard]] constexpr Dimension operator""_vw(unsigned long long value) {
            return Dimension::PctViewportW(static_cast<std::int32_t>(value));
        }
        [[nodiscard]] constexpr Dimension operator""_vh(unsigned long long value) {
            return Dimension::PctViewportH(static_cast<std::int32_t>(value));
        }
    } /* namespace literals */

} /* namespace aura::ui */
