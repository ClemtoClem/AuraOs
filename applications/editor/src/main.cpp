/**
 * @file main.cpp
 * @brief Editeur de texte : tampon fixe, sauvegarde deterministe.
 */

#include "app/application.hpp"

#include <new>

#include "config/settings.hpp"

#include "core/text.hpp"
#include "sys/abi.hpp"
#include "ui/factory.hpp"
#include "ui/theme.hpp"

namespace {

    namespace app = aura::app;
    namespace config = aura::config;
    namespace core = aura::core;
    namespace gfx = aura::gfx;
    namespace kernel = ::kernel;
    namespace ui = aura::ui;

    constexpr std::size_t BUFFER_CAPACITY = 16384;
    constexpr std::int32_t CELL_WIDTH = 8;
    constexpr std::int32_t CELL_HEIGHT = 16;
    constexpr std::int32_t TOOLBAR_HEIGHT = 36;
    constexpr std::int32_t STATUS_HEIGHT = 22;

    class EditorApplication final : public app::Application {
    public:
        explicit EditorApplication(app::Context& context);
        ~EditorApplication() override = default;

        void Draw(gfx::Canvas& canvas) override;
        bool OnEvent(const ui::Event& event) override;
        void OnMessage(const kernel::proc::Message& message) override;
        void OnTick(std::uint64_t uptime_ms) override;

    private:
        void Build();
        void ApplyTheme();
        void RefreshStatus();
        static void OnSave(void* context, ui::Widget&);
        static void DrawBody(void* context, gfx::Canvas& canvas,
                             gfx::Rect<std::int32_t> bounds, const ui::Theme& theme);
        static bool HandleBody(void* context, const ui::Event& event);
        void Load(core::StringView path);
        bool Save();
        void Insert(char character);
        void InsertNewline();
        void Backspace();
        void DeleteForward();
        void MoveLeft();
        void MoveRight();
        void MoveUp();
        void MoveDown();
        void MoveHome();
        void MoveEnd();
        [[nodiscard]] std::size_t LineStart(std::size_t index) const;
        [[nodiscard]] std::size_t LineEnd(std::size_t index) const;
        [[nodiscard]] std::size_t LineIndex(std::size_t index) const;
        [[nodiscard]] std::size_t Column(std::size_t index) const;
        [[nodiscard]] std::size_t LineCount() const;
        [[nodiscard]] std::size_t IndexAt(std::size_t line, std::size_t column) const;
        void EnsureVisible();
        void Status(core::StringView text);

        app::Context& m_context;
        ui::Theme m_theme = ui::Theme::Dark();
        std::uint64_t m_last_theme = 0;
        alignas(16) unsigned char m_arena[32 * 1024]{};
        ui::Ui m_ui;
        ui::Widget* m_root_widget = nullptr;
        ui::Widget* m_header_widget = nullptr;
        ui::Widget* m_path_widget = nullptr;
        ui::Widget* m_status_widget = nullptr;
        char m_buffer[BUFFER_CAPACITY]{};
        std::size_t m_length = 0;
        std::size_t m_cursor = 0;
        std::size_t m_preferred_column = 0;
        std::size_t m_scroll_line = 0;
        std::int32_t m_visible_rows = 1;
        gfx::Rect<std::int32_t> m_body_bounds{};
        core::BasicText<192> m_path{};
        core::BasicText<96> m_status{};
        bool m_modified = false;
    };

    [[nodiscard]] bool Printable(std::uint32_t codepoint) {
        return codepoint >= 0x20 && codepoint < 0x7F;
    }

} /* namespace */

EditorApplication::EditorApplication(app::Context& context)
    : m_context(context), m_ui(m_arena, sizeof(m_arena), ui::Theme::Dark()) {
    config::SystemSettings settings;
    (void)config::LoadSettings(settings);
    m_theme = ui::Theme::Named(core::StringView{settings.theme});
    m_ui.SetTheme(m_theme);
    Build();
    const core::StringView argument = context.Argument();
    Load(argument.Empty() ? core::StringView{"/tmp/note.txt"} : argument);
    RefreshStatus();
}

void EditorApplication::Build() {
    ui::NodeBuilder root = ui::Box()
                               .Background(m_theme.palette.background)
                               .Ref(m_root_widget);
    root.Add(ui::Row()
                 .Padding(8)
                 .Gap(8)
                 .Background(m_theme.palette.surface)
                 .Ref(m_header_widget)
                 .Children({
                     ui::Text("").Grow(1).Ref(m_path_widget),
                     ui::factory::Button("Enregistrer")
                         .OnClick(&EditorApplication::OnSave, this),
                 }));
    root.Add(ui::factory::Canvas(&EditorApplication::DrawBody,
                                 &EditorApplication::HandleBody, this)
                 .Grow(1));
    root.Add(ui::Text("").Margin(4).Ref(m_status_widget));
    m_ui.Root(root);
}

void EditorApplication::ApplyTheme() {
    m_ui.SetTheme(m_theme);
    if (m_root_widget != nullptr) m_root_widget->SetBackground(m_theme.palette.background);
    if (m_header_widget != nullptr) m_header_widget->SetBackground(m_theme.palette.surface);
    if (m_root_widget != nullptr) m_root_widget->InvalidateLayout();
}

void EditorApplication::OnSave(void* context, ui::Widget&) {
    auto* application = static_cast<EditorApplication*>(context);
    (void)application->Save();
    application->RefreshStatus();
    application->m_context.Damage();
}

void EditorApplication::RefreshStatus() {
    const std::size_t line = LineIndex(m_cursor);
    const std::size_t column = Column(m_cursor);
    core::BasicText<160> status;
    status.Append(m_modified ? "modifie" : "propre");
    status.Append("  ligne ");
    status.AppendUnsigned(line + 1);
    status.Append(", col ");
    status.AppendUnsigned(column + 1);
    status.Append("  Ctrl+S enregistrer");
    if (!m_status.Empty()) {
        status.Append("  ");
        status.Append(m_status.View());
    }
    if (m_status_widget != nullptr) {
        static_cast<ui::Label*>(m_status_widget)->SetText(status.View());
    }
    if (m_path_widget != nullptr) {
        static_cast<ui::Label*>(m_path_widget)->SetText(m_path.View());
    }
    if (m_root_widget != nullptr) m_root_widget->InvalidateLayout();
}

void EditorApplication::DrawBody(void* context, gfx::Canvas& canvas,
                                 gfx::Rect<std::int32_t> bounds,
                                 const ui::Theme& theme) {
    auto* application = static_cast<EditorApplication*>(context);
    application->m_body_bounds = bounds;
    const gfx::Rect<std::int32_t> area = bounds.Inset(8);
    application->m_visible_rows = area.height / CELL_HEIGHT;
    if (application->m_visible_rows < 1) application->m_visible_rows = 1;
    application->EnsureVisible();
    const std::size_t line = application->LineIndex(application->m_cursor);
    const std::size_t column = application->Column(application->m_cursor);
    const std::int32_t cursor_x =
        area.x + static_cast<std::int32_t>(column) * CELL_WIDTH;
    const std::int32_t cursor_y =
        area.y + static_cast<std::int32_t>(line - application->m_scroll_line) *
                     CELL_HEIGHT;
    std::size_t position = 0;
    std::size_t current_line = 0;
    while (position < application->m_length &&
           current_line < application->m_scroll_line) {
        if (application->m_buffer[position] == '\n') ++current_line;
        ++position;
    }
    for (std::int32_t row = 0; row < application->m_visible_rows; ++row) {
        const std::size_t end = application->LineEnd(position);
        const std::int32_t y = area.y + row * CELL_HEIGHT;
        if (position < application->m_length || row == 0) {
            const std::size_t length = end - position;
            canvas.DrawTextClipped(
                gfx::Rect<std::int32_t>{area.x, y, area.width, CELL_HEIGHT},
                area.x, y,
                core::StringView{application->m_buffer + position, length},
                theme.palette.text);
        }
        if (end >= application->m_length) break;
        position = end + 1;
    }
    if (cursor_y >= area.y && cursor_y < area.Bottom()) {
        canvas.FillRect(
            gfx::Rect<std::int32_t>{cursor_x, cursor_y, 2, CELL_HEIGHT},
            theme.palette.accent);
    }
}

bool EditorApplication::HandleBody(void* context, const ui::Event& event) {
    auto* application = static_cast<EditorApplication*>(context);
    if (event.type == ui::EventType::MouseDown &&
        application->m_body_bounds.Contains(event.position)) {
        const gfx::Rect<std::int32_t> area = application->m_body_bounds.Inset(8);
        const std::size_t row = static_cast<std::size_t>(
            (event.position.y - area.y) / CELL_HEIGHT);
        const std::size_t column = static_cast<std::size_t>(
            (event.position.x - area.x) / CELL_WIDTH);
        application->m_cursor =
            application->IndexAt(application->m_scroll_line + row, column);
        application->m_preferred_column = application->Column(application->m_cursor);
        application->RefreshStatus();
        application->m_context.Damage();
        return true;
    }
    return false;
}

void EditorApplication::Status(core::StringView text) {
    m_status.Assign(text);
}

void EditorApplication::Load(core::StringView path) {
    m_path.Assign(path);
    m_length = 0;
    m_cursor = 0;
    m_scroll_line = 0;
    m_modified = false;
    m_status.Clear();

    kernel::sys::FileStat stat;
    const auto stated = kernel::sys::Invoke(
        kernel::sys::Number::FileStat,
        kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                              path.Size(),
                              reinterpret_cast<std::uintptr_t>(&stat)));
    if (!stated.IsOk()) {
        Status("nouveau fichier");
        return;
    }
    if (stat.size >= BUFFER_CAPACITY) {
        Status("fichier trop grand");
        return;
    }
    const auto read = kernel::sys::Invoke(
        kernel::sys::Number::FileRead,
        kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                              path.Size(), 0,
                              reinterpret_cast<std::uintptr_t>(m_buffer),
                              stat.size));
    if (!read.IsOk()) {
        Status("lecture impossible");
        return;
    }
    m_length = static_cast<std::size_t>(read.value);
    if (m_length > BUFFER_CAPACITY) m_length = BUFFER_CAPACITY;
    Status("fichier charge");
}

bool EditorApplication::Save() {
    (void)kernel::sys::Invoke(
        kernel::sys::Number::FileRemove,
        kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(m_path.CStr()),
                              m_path.Size()));
    const auto written = kernel::sys::Invoke(
        kernel::sys::Number::FileWrite,
        kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(m_path.CStr()),
                              m_path.Size(), 0,
                              reinterpret_cast<std::uintptr_t>(m_buffer),
                              m_length, 1));
    if (!written.IsOk()) {
        Status("ecriture impossible");
        return false;
    }
    m_modified = false;
    Status("enregistre");
    return true;
}

std::size_t EditorApplication::LineStart(std::size_t index) const {
    if (index > m_length) index = m_length;
    while (index > 0 && m_buffer[index - 1] != '\n') --index;
    return index;
}

std::size_t EditorApplication::LineEnd(std::size_t index) const {
    if (index > m_length) index = m_length;
    while (index < m_length && m_buffer[index] != '\n') ++index;
    return index;
}

std::size_t EditorApplication::LineIndex(std::size_t index) const {
    std::size_t line = 0;
    for (std::size_t position = 0; position < index && position < m_length;
         ++position) {
        if (m_buffer[position] == '\n') ++line;
    }
    return line;
}

std::size_t EditorApplication::Column(std::size_t index) const {
    return index - LineStart(index);
}

std::size_t EditorApplication::LineCount() const {
    std::size_t lines = 1;
    for (std::size_t position = 0; position < m_length; ++position) {
        if (m_buffer[position] == '\n') ++lines;
    }
    return lines;
}

std::size_t EditorApplication::IndexAt(std::size_t line, std::size_t column) const {
    std::size_t current_line = 0;
    std::size_t position = 0;
    while (position < m_length && current_line < line) {
        if (m_buffer[position] == '\n') ++current_line;
        ++position;
    }
    const std::size_t end = LineEnd(position);
    const std::size_t available = end - position;
    return position + (column < available ? column : available);
}

void EditorApplication::Insert(char character) {
    if (m_length >= BUFFER_CAPACITY) {
        Status("tampon plein");
        return;
    }
    for (std::size_t index = m_length; index > m_cursor; --index) {
        m_buffer[index] = m_buffer[index - 1];
    }
    m_buffer[m_cursor] = character;
    ++m_cursor;
    ++m_length;
    m_modified = true;
}

void EditorApplication::InsertNewline() {
    Insert('\n');
}

void EditorApplication::Backspace() {
    if (m_cursor == 0) return;
    for (std::size_t index = m_cursor - 1; index + 1 < m_length; ++index) {
        m_buffer[index] = m_buffer[index + 1];
    }
    --m_cursor;
    --m_length;
    m_modified = true;
}

void EditorApplication::DeleteForward() {
    if (m_cursor >= m_length) return;
    for (std::size_t index = m_cursor; index + 1 < m_length; ++index) {
        m_buffer[index] = m_buffer[index + 1];
    }
    --m_length;
    m_modified = true;
}

void EditorApplication::MoveLeft() {
    if (m_cursor > 0) --m_cursor;
    m_preferred_column = Column(m_cursor);
}

void EditorApplication::MoveRight() {
    if (m_cursor < m_length) ++m_cursor;
    m_preferred_column = Column(m_cursor);
}

void EditorApplication::MoveUp() {
    const std::size_t line = LineIndex(m_cursor);
    if (line == 0) return;
    m_cursor = IndexAt(line - 1, m_preferred_column);
}

void EditorApplication::MoveDown() {
    const std::size_t line = LineIndex(m_cursor);
    if (line + 1 >= LineCount()) return;
    m_cursor = IndexAt(line + 1, m_preferred_column);
}

void EditorApplication::MoveHome() {
    m_cursor = LineStart(m_cursor);
    m_preferred_column = 0;
}

void EditorApplication::MoveEnd() {
    m_cursor = LineEnd(m_cursor);
    m_preferred_column = Column(m_cursor);
}

void EditorApplication::EnsureVisible() {
    const std::size_t line = LineIndex(m_cursor);
    if (line < m_scroll_line) m_scroll_line = line;
    const std::size_t visible = static_cast<std::size_t>(m_visible_rows);
    if (visible != 0 && line >= m_scroll_line + visible) {
        m_scroll_line = line - visible + 1;
    }
}

void EditorApplication::OnTick(std::uint64_t uptime_ms) {
    if (uptime_ms - m_last_theme < 1000) return;
    m_last_theme = uptime_ms;
    config::SystemSettings settings;
    if (!config::LoadSettings(settings)) return;
    const ui::Theme theme =
        ui::Theme::Named(core::StringView{settings.theme});
    if (theme.palette.background != m_theme.palette.background) {
        m_theme = theme;
        ApplyTheme();
        m_context.Damage();
    }
}

void EditorApplication::Draw(gfx::Canvas& canvas) {
    canvas.Clear(m_theme.palette.background);
    m_ui.Render(canvas);
}

bool EditorApplication::OnEvent(const ui::Event& event) {
    if (event.type == ui::EventType::Wheel) {
        if (event.wheel > 0 && m_scroll_line > 0) --m_scroll_line;
        if (event.wheel < 0 &&
            m_scroll_line + static_cast<std::size_t>(m_visible_rows) <
                LineCount() - 1) {
            ++m_scroll_line;
        }
        m_context.Damage();
        return true;
    }
    if (event.type == ui::EventType::KeyDown) {
        if (event.control && (event.codepoint == 's' || event.codepoint == 'S')) {
            (void)Save();
            RefreshStatus();
            m_context.Damage();
            return true;
        }
        switch (event.key) {
        case static_cast<std::uint16_t>(ui::Key::Enter): InsertNewline(); break;
        case static_cast<std::uint16_t>(ui::Key::Backspace): Backspace(); break;
        case static_cast<std::uint16_t>(ui::Key::Delete): DeleteForward(); break;
        case static_cast<std::uint16_t>(ui::Key::Left): MoveLeft(); break;
        case static_cast<std::uint16_t>(ui::Key::Right): MoveRight(); break;
        case static_cast<std::uint16_t>(ui::Key::Up): MoveUp(); break;
        case static_cast<std::uint16_t>(ui::Key::Down): MoveDown(); break;
        case static_cast<std::uint16_t>(ui::Key::Home): MoveHome(); break;
        case static_cast<std::uint16_t>(ui::Key::End): MoveEnd(); break;
        default:
            if (!event.control && !event.alt && Printable(event.codepoint)) {
                Insert(static_cast<char>(event.codepoint));
                m_preferred_column = Column(m_cursor);
            }
            break;
        }
        RefreshStatus();
        m_context.Damage();
        return true;
    }
    const bool handled = m_ui.Handle(event);
    if (handled) m_context.Damage();
    return handled;
}

void EditorApplication::OnMessage(const kernel::proc::Message& message) {
    if (message.kind == kernel::proc::MessageKind::AppEvent) {
        m_context.Resize(static_cast<std::int32_t>(message.a),
                         static_cast<std::int32_t>(message.b));
        m_context.Damage();
    } else if (message.kind == kernel::proc::MessageKind::AppClose) {
        m_context.RequestClose();
    }
}

namespace {

    void EditorMain(app::Context& context) {
        alignas(EditorApplication) static unsigned char storage[
            sizeof(EditorApplication)]{};
        auto* application = new (static_cast<void*>(storage))
            EditorApplication(context);
        app::Run(context, *application);
    }

} /* namespace */

APP_REGISTER(editor) = {
    "editor",
    "Editeur",
    "Editeur de texte et de code",
    "txt,md,h,hpp,c,cpp,json,conf,log",
    &EditorMain,
};
