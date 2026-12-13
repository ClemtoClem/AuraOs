#include "app/widget_application.hpp"

#include "sys/abi.hpp"

namespace aura::app {

WidgetApplication::WidgetApplication(Context& context, void* arena, std::size_t arena_size)
    : m_context(context),
      m_theme(ui::Theme::Named(aura::kernel::lib::StringView{config::Current().theme})),
      m_ui(arena, arena_size, m_theme),
      m_compact(context.Compact()) {}

void WidgetApplication::OnStart() {
    Rebuild();
}

void WidgetApplication::Rebuild() {
    OnBeforeRebuild();
    const ui::BuildScope scope(m_ui);
    m_ui.Reset();
    m_ui.SetTheme(m_theme);
    ui::NodeBuilder root = ui::Box().Background(m_theme.palette.background);
    Build(root);
    m_ui.Root(root);
    if (m_ui.Overflowed()) {
        // Les widgets en trop partagent un emplacement de secours : l'interface
        // est degradee. Le signaler plutot que de laisser un ecran incomplet.
        constexpr aura::kernel::lib::StringView warning{"[app] arene d'interface trop petite\n"};
        (void)aura::kernel::sys::Log(warning.Data(), warning.Size());
    }
    m_context.Damage();
}

void WidgetApplication::Draw(gfx::Canvas& canvas) {
    if (m_rebuild) {
        m_rebuild = false;
        Rebuild();
    }
    canvas.Clear(m_theme.palette.background);
    m_ui.Render(canvas);
    DrawOverlay(canvas);
}

bool WidgetApplication::OnEvent(const ui::Event& event) {
    bool handled = HandleOverlay(event);
    if (!handled && event.type == ui::EventType::KeyDown) handled = OnShortcut(event);
    if (!handled) handled = m_ui.Handle(event);
    if (m_rebuild) {
        m_rebuild = false;
        Rebuild();
        handled = true;
    }
    return handled;
}

void WidgetApplication::OnResize(std::int32_t width, std::int32_t height) {
    (void)width;
    (void)height;
    // Passage bureau <-> mobile : l'arbre change de forme, pas seulement de taille.
    if (m_context.Compact() != m_compact) {
        m_compact = m_context.Compact();
        Rebuild();
    }
}

void WidgetApplication::OnSettingsChanged(const config::SystemSettings& settings) {
    const ui::Theme theme = ui::Theme::Named(aura::kernel::lib::StringView{settings.theme});
    if (theme.palette.background == m_theme.palette.background) return;
    m_theme = theme;
    Rebuild();
}

ui::NodeBuilder WidgetApplication::Toolbar() const {
    return ui::Row()
        .Justify(ui::Justify::Start)
        .Padding(m_compact ? 6 : 8)
        .Gap(6)
        .AlignItems(ui::Align::Center)
        .Background(m_theme.palette.surface);
}

ui::NodeBuilder WidgetApplication::Title(aura::kernel::lib::StringView text) const {
    return ui::factory::Text(text).Bold().Margin(4);
}

ui::NodeBuilder WidgetApplication::Caption(aura::kernel::lib::StringView text) const {
    return ui::factory::Text(text).Foreground(m_theme.palette.text_dim);
}

ui::NodeBuilder WidgetApplication::Card() const {
    return ui::Column()
        .Justify(ui::Justify::Start)
        .Padding(m_compact ? 10 : 14)
        .Gap(8)
        .Radius(10)
        .Background(m_theme.palette.surface)
        .Border(m_theme.palette.border.WithAlpha(160));
}

ui::NodeBuilder WidgetApplication::Tool(ui::Glyph glyph, aura::kernel::lib::StringView label,
                                        ui::Widget::Action action, void* context) const {
    return ui::factory::Button(m_compact ? aura::kernel::lib::StringView{} : label, action, context)
        .Icon(glyph)
        .Flat();
}

void WidgetApplication::SetLabel(ui::Widget* widget, aura::kernel::lib::StringView text) {
    if (widget == nullptr) return;
    static_cast<ui::Label*>(widget)->SetText(text);
    widget->InvalidateLayout();
}

} /* namespace aura::app */
