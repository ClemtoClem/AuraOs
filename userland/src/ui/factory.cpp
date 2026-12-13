#include "ui/factory.hpp"
#include "ui/layout.hpp"

#include "memory/sync/spinlock.hpp"
#include "sched/runtime.hpp"

namespace aura::ui {

namespace {

    Ui* g_current = nullptr;
    constinit aura::kernel::memory::Spinlock g_build_lock{};

    Ui& RequireUi() {
        if (g_current != nullptr) return *g_current;
        alignas(16) static unsigned char storage[64 * 1024];
        static Ui* fallback = nullptr;
        if (fallback == nullptr) {
            fallback = new (static_cast<void*>(storage))
                Ui(storage, sizeof(storage), Theme::Dark());
        }
        return *fallback;
    }

} /* namespace */

BuildScope::BuildScope(Ui& ui) {
    // Ceder le processeur plutot que tourner : la construction d'un arbre
    // peut durer plus qu'une tranche de temps sur un seul cœur.
    while (!g_build_lock.TryLock()) {
        (void)aura::kernel::sched::Yield();
    }
    m_previous = g_current;
    g_current = &ui;
}

BuildScope::~BuildScope() {
    g_current = m_previous;
    g_build_lock.Unlock();
}

Ui::Ui(void* storage, std::size_t size, const Theme& theme)
    : m_arena(storage, size), m_theme(theme) {
    g_current = this;
}

Ui::~Ui() {
    if (g_current == this) g_current = nullptr;
}

void Ui::Register(Widget& widget) {
    if (m_registry_count < MAX_REGISTRY) {
        m_registry[m_registry_count++] = &widget;
    }
}

Widget* Ui::Find(WidgetId id) const {
    for (std::size_t index = 0; index < m_registry_count; ++index) {
        if (m_registry[index] != nullptr && m_registry[index]->Id() == id) {
            return m_registry[index];
        }
    }
    return nullptr;
}

void Ui::Root(NodeBuilder root) {
    m_root = &root.Target();
}

void Ui::Update() {
    if (m_root == nullptr) return;
    LayoutContext context{};
    context.root_w = m_root->Bounds().width;
    context.root_h = m_root->Bounds().height;
    context.viewport_w = context.root_w;
    context.viewport_h = context.root_h;
    context.parent_w = context.root_w;
    context.parent_h = context.root_h;
    context.parent_font = m_theme.font_scale * 16;
    context.root_font = context.parent_font;
    if (context.root_w <= 0 || context.root_h <= 0) return;
    ResolveFonts(*m_root, context.root_font);
    m_root->ArrangeWithContext(
        gfx::Rect<std::int32_t>{0, 0, context.root_w, context.root_h}, context);
}

void Ui::Render(gfx::Canvas& canvas) {
    if (m_root == nullptr) return;
    LayoutContext context{};
    context.root_w = canvas.Width();
    context.root_h = canvas.Height();
    context.viewport_w = canvas.Width();
    context.viewport_h = canvas.Height();
    context.parent_w = canvas.Width();
    context.parent_h = canvas.Height();
    context.parent_font = m_theme.font_scale * 16;
    context.root_font = context.parent_font;
    ResolveFonts(*m_root, context.root_font);
    m_root->ArrangeWithContext(
        gfx::Rect<std::int32_t>{0, 0, canvas.Width(), canvas.Height()}, context);
    m_root->Draw(canvas, m_theme);
}

void Ui::Render(gfx::Canvas& canvas, gfx::Rect<std::int32_t> area) {
    if (m_root == nullptr || area.width <= 0 || area.height <= 0) return;
    LayoutContext context{};
    context.root_w = area.width;
    context.root_h = area.height;
    context.viewport_w = area.width;
    context.viewport_h = area.height;
    context.parent_w = area.width;
    context.parent_h = area.height;
    context.parent_font = m_theme.font_scale * 16;
    context.root_font = context.parent_font;
    ResolveFonts(*m_root, context.root_font);
    m_root->ArrangeWithContext(area, context);
    m_root->Draw(canvas, m_theme);
}

bool Ui::Handle(const Event& event) {
    return m_root != nullptr && m_root->OnEvent(event);
}

void Ui::Reset() {
    m_arena.Reset();
    m_root = nullptr;
    m_registry_count = 0;
    m_next_id = 0;
    m_overflow = false;
}

namespace factory {

NodeBuilder Box() {
    Ui& ui = RequireUi();
    return NodeBuilder(ui.Create<Container>(Container::Direction::Vertical), ui);
}

NodeBuilder Row() {
    Ui& ui = RequireUi();
    return NodeBuilder(ui.Create<Container>(Container::Direction::Horizontal), ui);
}

NodeBuilder Column() {
    Ui& ui = RequireUi();
    return NodeBuilder(ui.Create<Container>(Container::Direction::Vertical), ui);
}

NodeBuilder Panel() {
    Ui& ui = RequireUi();
    return NodeBuilder(ui.Create<::aura::ui::Panel>(), ui);
}

NodeBuilder Text(aura::kernel::lib::StringView text) {
    Ui& ui = RequireUi();
    return NodeBuilder(ui.Create<Label>(text), ui);
}

NodeBuilder Button(aura::kernel::lib::StringView text) {
    Ui& ui = RequireUi();
    return NodeBuilder(ui.Create<::aura::ui::Button>(text), ui);
}

NodeBuilder Button(aura::kernel::lib::StringView text, aura::ui::Widget::Action onclick, void *context) {
    Ui& ui = RequireUi();
    auto& btn = ui.Create<::aura::ui::Button>(text);
    btn.SetOnClick(onclick, context);
    return NodeBuilder(btn, ui);
}

NodeBuilder Spacer() {
    Ui& ui = RequireUi();
    return NodeBuilder(ui.Create<::aura::ui::SpacerWidget>(), ui);
}

NodeBuilder Separator() {
    Ui& ui = RequireUi();
    return NodeBuilder(ui.Create<::aura::ui::SeparatorWidget>(), ui);
}

NodeBuilder Canvas(CanvasView::DrawFn draw, CanvasView::EventFn event,
                   void* context) {
    Ui& ui = RequireUi();
    CanvasView& view = ui.Create<CanvasView>();
    view.SetDrawCallback(draw, context);
    view.SetEventCallback(event, context);
    return NodeBuilder(view, ui);
}

} /* namespace factory */

} /* namespace aura::ui */
