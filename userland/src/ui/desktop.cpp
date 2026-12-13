#include "ui/desktop.hpp"

#include "gfx/wallpaper.hpp"
#include "security/accounts.hpp"
#include "ui/avatar.hpp"
#include "ui/icons.hpp"

namespace aura::ui {

namespace {

    using Rect = gfx::Rect<std::int32_t>;
    using Point = gfx::Point<std::int32_t>;
    using Part = Window::Part;

    constexpr std::int32_t TASK_TILE = 44;
    constexpr std::int32_t TASK_GAP = 4;
    constexpr std::int32_t TRAY_WIDTH = 128;
    constexpr std::int32_t SHOW_DESKTOP_WIDTH = 8;
    constexpr std::int32_t SUMMARY_WIDTH = 236;
    constexpr std::int32_t MENU_WIDTH = 640;
    constexpr std::int32_t MENU_HEIGHT = 560;
    constexpr std::int32_t MENU_PADDING = 24;
    constexpr std::int32_t MENU_TILE_W = 100;
    constexpr std::int32_t MENU_TILE_H = 92;
    constexpr std::int32_t MENU_ROW_H = 54;
    constexpr std::int32_t MENU_FOOTER = 64;
    constexpr std::int32_t TOAST_WIDTH = 340;
    constexpr std::int32_t TOAST_HEIGHT = 68;
    constexpr std::uint64_t DOUBLE_CLICK_MS = 450;
    constexpr std::uint64_t TOAST_MS = 4500;
    constexpr std::size_t NONE = static_cast<std::size_t>(-1);

    // Fleche classique : X = contour noir, o = remplissage blanc.
    constexpr const char* ARROW[] = {
        "X          ", "XX         ", "XoX        ", "XooX       ", "XoooX      ",
        "XooooX     ", "XoooooX    ", "XooooooX   ", "XoooooooX  ", "XooooooooX ",
        "XoooooXXXXX", "XooXooX    ", "XoX XooX   ", "XX  XooX   ", "X    XooX  ",
        "     XooX  ", "      XX   ",
    };

    [[nodiscard]] char Lower(char character) {
        return character >= 'A' && character <= 'Z' ? static_cast<char>(character + 32) : character;
    }

    [[nodiscard]] bool ContainsFolded(aura::kernel::lib::StringView haystack, aura::kernel::lib::StringView needle) {
        if (needle.Empty()) return true;
        if (needle.Size() > haystack.Size()) return false;
        for (std::size_t start = 0; start + needle.Size() <= haystack.Size(); ++start) {
            std::size_t index = 0;
            while (index < needle.Size() && Lower(haystack[start + index]) == Lower(needle[index])) {
                ++index;
            }
            if (index == needle.Size()) return true;
        }
        return false;
    }

    [[nodiscard]] bool IsKey(const Event& event, Key key) {
        return event.key == static_cast<std::uint32_t>(key);
    }

    void AppendUtf8(aura::kernel::lib::BasicText<32>& text, std::uint32_t codepoint) {
        if (codepoint < 0x80) {
            text.Append(static_cast<char>(codepoint));
        } else if (codepoint < 0x800) {
            text.Append(static_cast<char>(0xC0 | (codepoint >> 6)));
            text.Append(static_cast<char>(0x80 | (codepoint & 0x3F)));
        } else if (codepoint < 0x10000) {
            text.Append(static_cast<char>(0xE0 | (codepoint >> 12)));
            text.Append(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            text.Append(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
    }

    void RemoveLastCharacter(aura::kernel::lib::BasicText<32>& text) {
        aura::kernel::lib::StringView view = text.View();
        std::size_t size = view.Size();
        while (size > 0) {
            --size;
            if ((static_cast<std::uint8_t>(view[size]) & 0xC0) != 0x80) break;
        }
        aura::kernel::lib::BasicText<32> copy;
        copy.Assign(view.Sub(0, size));
        text.Assign(copy.View());
    }

    /// Trait de curseur dessine deux fois : contour noir epais, coeur blanc.
    void CursorStroke(gfx::Canvas& canvas, Point a, Point b) {
        canvas.DrawLine(a, b, gfx::Color::Rgb(0x000000), 3);
    }
    void CursorCore(gfx::Canvas& canvas, Point a, Point b) {
        canvas.DrawLine(a, b, gfx::Color::Rgb(0xFFFFFF), 1);
    }

} /* namespace */

// ============================================================================
// CYCLE DE VIE ET FENETRES
// ============================================================================

void Desktop::Initialise(gfx::Canvas& canvas) {
    if (m_canvas != nullptr) {
        Resize(canvas);
        return;
    }
    m_canvas = &canvas;
    m_last_width = canvas.Width();
    m_last_height = canvas.Height();
    m_cursor = Point{canvas.Width() / 2, canvas.Height() / 2};
    RenderWallpaper();
    InvalidateAll();
}

bool Desktop::Tablet() const {
    if (m_mode == DesktopMode::Tablet) return true;
    if (m_mode == DesktopMode::Desktop || m_canvas == nullptr) return false;
    const Rect primary = PrimaryMonitor();
    return primary.width < 720 || primary.height > primary.width;
}

void Desktop::SetMonitors(const Rect* monitors, std::size_t count, std::size_t primary) {
    m_monitor_count = count < MAX_MONITORS ? count : MAX_MONITORS;
    for (std::size_t index = 0; index < m_monitor_count; ++index) m_monitors[index] = monitors[index];
    m_primary = primary < m_monitor_count ? primary : 0;
    m_wallpaper_dirty = true;  // recalcule a la prochaine composition
    InvalidateAll();
}

Rect Desktop::PrimaryMonitor() const {
    if (m_canvas == nullptr) return Rect{};
    if (m_monitor_count == 0) return Rect{0, 0, m_canvas->Width(), m_canvas->Height()};
    return m_monitors[m_primary];
}

Rect Desktop::MonitorAt(Point point) const {
    if (m_monitor_count == 0) return PrimaryMonitor();
    std::size_t best = m_primary;
    std::int64_t best_distance = -1;
    for (std::size_t index = 0; index < m_monitor_count; ++index) {
        const Rect& monitor = m_monitors[index];
        if (monitor.Contains(point)) return monitor;
        const std::int64_t dx = point.x < monitor.x ? monitor.x - point.x
                                : (point.x >= monitor.Right() ? point.x - monitor.Right() + 1 : 0);
        const std::int64_t dy = point.y < monitor.y ? monitor.y - point.y
                                : (point.y >= monitor.Bottom() ? point.y - monitor.Bottom() + 1 : 0);
        const std::int64_t distance = dx * dx + dy * dy;
        if (best_distance < 0 || distance < best_distance) {
            best = index;
            best_distance = distance;
        }
    }
    return m_monitors[best];
}

Rect Desktop::WorkArea() const {
    const Rect primary = PrimaryMonitor();
    return Rect{primary.x, primary.y, primary.width, primary.height - m_theme.taskbar_height};
}

Rect Desktop::WorkAreaAt(Point point) const {
    const Rect monitor = MonitorAt(point);
    return monitor == PrimaryMonitor() ? WorkArea() : monitor;
}

namespace {

    [[nodiscard]] Point CenterOf(const Rect& rect) {
        return Point{rect.x + rect.width / 2, rect.y + rect.height / 2};
    }

} /* namespace */

bool Desktop::Resizable(const Window& window) const {
    return !Tablet() && !window.Maximized() && !window.Snapped();
}

void Desktop::Resize(gfx::Canvas& canvas) {
    if (m_canvas == nullptr || canvas.Width() <= 0 || canvas.Height() <= 0) {
        m_canvas = nullptr;
        Initialise(canvas);
        return;
    }
    const std::int32_t old_width = m_last_width > 0 ? m_last_width : canvas.Width();
    const std::int32_t old_height = m_last_height > 0 ? m_last_height : canvas.Height();
    m_canvas = &canvas;
    m_last_width = canvas.Width();
    m_last_height = canvas.Height();

    m_cursor.x = (m_cursor.x * canvas.Width()) / old_width;
    m_cursor.y = (m_cursor.y * canvas.Height()) / old_height;
    if (m_cursor.x >= canvas.Width()) m_cursor.x = canvas.Width() - 1;
    if (m_cursor.y >= canvas.Height()) m_cursor.y = canvas.Height() - 1;

    for (std::size_t index = 0; index < m_count; ++index) {
        Window* window = m_windows[index];
        if (window == nullptr) continue;
        window->SetShowMaximize(!Tablet());
        const Rect area = WorkAreaAt(CenterOf(window->Bounds()));
        if (Tablet() || window->Maximized()) {
            window->Maximize(Tablet() ? WorkArea() : area);
        } else if (window->Snapped()) {
            const bool left = window->Bounds().x <= area.x;
            window->Snap(Rect{left ? area.x : area.x + area.width / 2, area.y, area.width / 2,
                              area.height});
        } else {
            // Mise a l'echelle proportionnelle, puis ramenee dans l'ecran.
            const Rect bounds = window->Bounds();
            std::int32_t x = (bounds.x * canvas.Width()) / old_width;
            std::int32_t y = (bounds.y * canvas.Height()) / old_height;
            std::int32_t width = (bounds.width * canvas.Width()) / old_width;
            std::int32_t height = (bounds.height * canvas.Height()) / old_height;
            if (width < 180) width = 180;
            if (height < 120) height = 120;
            if (x + width > canvas.Width()) x = canvas.Width() - width;
            if (y + height > canvas.Height()) y = canvas.Height() - height;
            if (x < 0) x = 0;
            if (y < 0) y = 0;
            window->Arrange(Rect{x, y, width, height});
        }
        NotifyResized(*window);
    }
    m_wallpaper_dirty = true;  // recalcule a la prochaine composition
    InvalidateAll();
}

std::size_t Desktop::IndexOf(const Window* window) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_windows[index] == window) return index;
    }
    return NONE;
}

Window* Desktop::AddWindow(Window& window) {
    if (IndexOf(&window) != NONE) {
        Focus(window);
        return &window;
    }
    if (m_count >= MAX_WINDOWS) {
        return nullptr;
    }
    m_windows[m_count++] = &window;
    window.SetVisible(true);
    window.SetMinimized(false);
    window.SetShowMaximize(!Tablet());
    if (Tablet()) {
        window.Maximize(WorkArea());
    }
    Focus(window);
    InvalidateTaskbar();
    return &window;
}

void Desktop::CloseWindow(Window& window) {
    const std::size_t index = IndexOf(&window);
    if (index == NONE) {
        return;
    }
    Invalidate(window.FrameBounds());
    for (std::size_t move = index + 1; move < m_count; ++move) {
        m_windows[move - 1] = m_windows[move];
    }
    m_windows[--m_count] = nullptr;
    if (m_hot_window == &window) m_hot_window = nullptr;
    if (m_capture == &window) m_capture = nullptr;
    if (m_button_window == &window) m_button_window = nullptr;
    if (m_last_caption_window == &window) m_last_caption_window = nullptr;
    if (m_drag_window == &window) {
        m_drag = DragKind::None;
        m_drag_window = nullptr;
        Invalidate(m_snap_preview.Expand(4));
        m_snap_preview = Rect{};
    }
    window.SetVisible(false);
    window.SetFocusedWindow(false);
    if (m_focused == &window) {
        m_focused = nullptr;
        FocusTopmost();
    }
    InvalidateTaskbar();
}

void Desktop::Raise(std::size_t index) {
    if (index >= m_count || index + 1 == m_count) {
        return;
    }
    Window* window = m_windows[index];
    for (std::size_t move = index + 1; move < m_count; ++move) {
        m_windows[move - 1] = m_windows[move];
    }
    m_windows[m_count - 1] = window;
    Invalidate(window->FrameBounds());
}

void Desktop::Focus(Window& window) {
    const std::size_t index = IndexOf(&window);
    if (index == NONE) {
        return;
    }
    if (window.Minimized()) {
        window.SetMinimized(false);
        Invalidate(window.FrameBounds());
    }
    Raise(index);
    if (m_focused != &window) {
        if (m_focused != nullptr) {
            m_focused->SetFocusedWindow(false);
            m_focused->SetFocus(false);
            Invalidate(m_focused->FrameBounds());
        }
        m_focused = &window;
        window.SetFocusedWindow(true);
        Invalidate(window.FrameBounds());
        InvalidateTaskbar();
    }
    window.SetFocus(true);
}

void Desktop::FocusTopmost() {
    for (std::size_t index = m_count; index != 0; --index) {
        Window* window = m_windows[index - 1];
        if (window != nullptr && window->Visible() && !window->Minimized()) {
            Focus(*window);
            return;
        }
    }
    if (m_focused != nullptr) {
        m_focused->SetFocusedWindow(false);
        m_focused->SetFocus(false);
    }
    m_focused = nullptr;
    InvalidateTaskbar();
}

void Desktop::Minimize(Window& window) {
    if (window.Minimized()) return;
    Invalidate(window.FrameBounds());
    window.SetMinimized(true);
    if (m_focused == &window) {
        window.SetFocusedWindow(false);
        window.SetFocus(false);
        m_focused = nullptr;
        FocusTopmost();
    }
    InvalidateTaskbar();
}

void Desktop::ToggleMaximize(Window& window) {
    if (Tablet()) return;
    Invalidate(window.FrameBounds());
    if (window.Maximized() || window.Snapped()) {
        window.Restore();
    } else {
        window.Maximize(WorkAreaAt(CenterOf(window.Bounds())));
    }
    Invalidate(window.FrameBounds());
    NotifyResized(window);
}

void Desktop::SetGeometry(Window& window, Rect bounds, bool notify) {
    Invalidate(window.FrameBounds());
    window.Arrange(bounds);
    Invalidate(window.FrameBounds());
    if (notify) NotifyResized(window);
}

void Desktop::NotifyResized(Window& window) {
    if (m_callbacks.resized != nullptr) {
        m_callbacks.resized(m_callbacks.context, window);
    }
}

void Desktop::InvalidateContent(Window& window) {
    if (!window.Visible() || window.Minimized()) return;
    Invalidate(window.ContentBounds());
}

void Desktop::SetLaunchers(const LauncherEntry* entries, std::size_t count) {
    m_launcher_count = count < MAX_LAUNCHERS ? count : MAX_LAUNCHERS;
    for (std::size_t index = 0; index < m_launcher_count; ++index) {
        m_launchers[index] = entries[index];
    }
    UpdateMenuResults();
    InvalidateTaskbar();
}

void Desktop::Launch(aura::kernel::lib::StringView id) {
    SetStartMenuOpen(false);
    if (m_callbacks.launch != nullptr) {
        m_callbacks.launch(m_callbacks.context, id);
    }
}

// ============================================================================
// ETAT AFFICHE
// ============================================================================

void Desktop::SetClock(aura::kernel::lib::StringView time, aura::kernel::lib::StringView date) {
    if (m_clock.Equals(time) && m_date.Equals(date)) return;
    m_clock.Assign(time);
    m_date.Assign(date);
    Invalidate(TrayRect());
}

void Desktop::SetMemory(std::uint64_t free_mib, std::uint64_t total_mib) {
    if (free_mib == m_free_mib && total_mib == m_total_mib) return;
    m_free_mib = free_mib;
    m_total_mib = total_mib;
    Invalidate(SummaryRect());
}

void Desktop::SetProcessCount(std::uint32_t count) {
    if (count == m_processes) return;
    m_processes = count;
    Invalidate(SummaryRect());
}

void Desktop::SetDeviceCount(std::uint32_t count) {
    if (count == m_devices) return;
    m_devices = count;
    Invalidate(SummaryRect());
}

void Desktop::SetNotification(aura::kernel::lib::StringView text) {
    Invalidate(ToastRect().Expand(24));
    m_notification.Assign(text);
    m_toast_visible = !text.Empty();
    m_notification_until = m_now + TOAST_MS;
    Invalidate(ToastRect().Expand(24));
}

void Desktop::SetTheme(const Theme& theme) {
    m_theme = theme;
    InvalidateAll();
}

void Desktop::SetMode(DesktopMode mode) {
    if (mode == m_mode) return;
    m_mode = mode;
    const Rect area = WorkArea();
    for (std::size_t index = 0; index < m_count; ++index) {
        Window* window = m_windows[index];
        window->SetShowMaximize(!Tablet());
        if (Tablet() && !window->Maximized()) {
            window->Maximize(area);
            NotifyResized(*window);
        } else if (!Tablet() && window->Maximized() && !window->RestoreBounds().Empty()) {
            window->Restore();
            NotifyResized(*window);
        }
    }
    InvalidateAll();
}

void Desktop::SetWallpaperBuffer(std::uint32_t* pixels, std::size_t capacity) {
    m_wallpaper = pixels;
    m_wallpaper_capacity = capacity;
    m_wallpaper_dirty = true;
    InvalidateAll();
}

void Desktop::SetWallpaper(aura::kernel::lib::StringView spec) {
    if (m_wallpaper_spec.Equals(spec) && m_wallpaper_ready) return;
    m_wallpaper_spec.Assign(spec);
    m_wallpaper_dirty = true;
    InvalidateAll();
}

void Desktop::RenderWallpaper() {
    m_wallpaper_ready = false;
    if (m_canvas == nullptr || m_wallpaper == nullptr) return;
    const std::size_t needed = static_cast<std::size_t>(m_canvas->Width()) *
                               static_cast<std::size_t>(m_canvas->Height());
    if (needed == 0 || needed > m_wallpaper_capacity) return;
    const std::int32_t stride = m_canvas->Width();
    // Un fond par ecran : chaque ecran voit l'image entiere, cadree pour lui.
    for (std::size_t index = 0; index < MonitorCount(); ++index) {
        Rect monitor = m_monitor_count == 0 ? PrimaryMonitor() : m_monitors[index];
        monitor = Rect::Intersection(monitor, Rect{0, 0, m_canvas->Width(), m_canvas->Height()});
        if (monitor.Empty()) continue;
        gfx::Canvas target{m_wallpaper + static_cast<std::size_t>(monitor.y) * static_cast<std::size_t>(stride) +
                               static_cast<std::size_t>(monitor.x),
                           monitor.width, monitor.height, stride};
        (void)gfx::wallpaper::Render(m_wallpaper_spec.View(), target);
    }
    m_wallpaper_ready = true;
}

void Desktop::Tick(std::uint64_t now_ms) {
    m_now = now_ms;
    if (m_overlay != nullptr) m_overlay->Tick(now_ms);
    if (m_toast_visible && now_ms >= m_notification_until) {
        m_toast_visible = false;
        Invalidate(ToastRect().Expand(24));
    }
}

void Desktop::SetCursor(Point point) {
    Invalidate(CursorRect(m_cursor));
    m_cursor = point;
    Invalidate(CursorRect(m_cursor));
}

void Desktop::SetStartMenuOpen(bool open) {
    if (open == m_menu_open) return;
    InvalidateMenu();
    m_menu_open = open;
    m_query.Clear();
    m_menu_selection = 0;
    m_menu_hover = MAX_LAUNCHERS;
    m_power_hover = -1;
    UpdateMenuResults();
    InvalidateMenu();
    InvalidateTaskbar();
}

void Desktop::InvalidateMenu() {
    Invalidate(StartMenuRect().Expand(32));
}

// ============================================================================
// GEOMETRIE
// ============================================================================

Rect Desktop::TaskbarRect() const {
    if (m_canvas == nullptr) return Rect{};
    const Rect primary = PrimaryMonitor();
    return Rect{primary.x, primary.Bottom() - m_theme.taskbar_height, primary.width,
                m_theme.taskbar_height};
}

Rect Desktop::ShowDesktopRect() const {
    const Rect bar = TaskbarRect();
    return Rect{bar.Right() - SHOW_DESKTOP_WIDTH, bar.y, SHOW_DESKTOP_WIDTH, bar.height};
}

Rect Desktop::TrayRect() const {
    const Rect bar = TaskbarRect();
    return Rect{bar.Right() - SHOW_DESKTOP_WIDTH - TRAY_WIDTH, bar.y, TRAY_WIDTH, bar.height};
}

Rect Desktop::SummaryRect() const {
    if (Tablet()) return Rect{};
    const Rect bar = TaskbarRect();
    return Rect{bar.x + 8, bar.y, SUMMARY_WIDTH, bar.height};
}

Rect Desktop::StartMenuRect() const {
    if (m_canvas == nullptr) return Rect{};
    const Rect area = WorkArea();
    std::int32_t width = MENU_WIDTH < area.width - 24 ? MENU_WIDTH : area.width - 24;
    std::int32_t height = MENU_HEIGHT < area.height - 24 ? MENU_HEIGHT : area.height - 24;
    if (Tablet()) {
        width = area.width - 24;
        height = area.height - 24;
    }
    return Rect{area.x + (area.width - width) / 2, area.Bottom() - 12 - height, width, height};
}

Rect Desktop::SearchRect() const {
    const Rect menu = StartMenuRect();
    return Rect{menu.x + MENU_PADDING, menu.y + MENU_PADDING, menu.width - MENU_PADDING * 2, 40};
}

Rect Desktop::PowerButtonRect(PowerAction action) const {
    const Rect menu = StartMenuRect();
    const std::int32_t y = menu.Bottom() - MENU_FOOTER + 12;
    const std::int32_t right = menu.Right() - MENU_PADDING;
    return action == PowerAction::Shutdown ? Rect{right - 40, y, 40, 40}
                                           : Rect{right - 88, y, 40, 40};
}

Rect Desktop::LockButtonRect() const {
    const Rect menu = StartMenuRect();
    return Rect{menu.Right() - MENU_PADDING - 136, menu.Bottom() - MENU_FOOTER + 12, 40, 40};
}

Rect Desktop::MenuItemRect(std::size_t slot) const {
    const Rect menu = StartMenuRect();
    const std::int32_t top = menu.y + MENU_PADDING + 40 + 52;
    const std::int32_t inner = menu.width - MENU_PADDING * 2;
    if (!m_query.Empty()) {
        return Rect{menu.x + MENU_PADDING, top + static_cast<std::int32_t>(slot) * (MENU_ROW_H + 4),
                    inner, MENU_ROW_H};
    }
    std::int32_t columns = inner / MENU_TILE_W;
    if (columns < 1) columns = 1;
    const std::int32_t spare = inner - columns * MENU_TILE_W;
    const auto index = static_cast<std::int32_t>(slot);
    return Rect{menu.x + MENU_PADDING + spare / 2 + (index % columns) * MENU_TILE_W,
                top + (index / columns) * (MENU_TILE_H + 8), MENU_TILE_W - 4, MENU_TILE_H};
}

Rect Desktop::ToastRect() const {
    const Rect bar = TaskbarRect();
    return Rect{bar.Right() - 12 - TOAST_WIDTH, bar.y - 12 - TOAST_HEIGHT, TOAST_WIDTH, TOAST_HEIGHT};
}

Rect Desktop::CursorRect(Point point) const {
    return Rect{point.x - 12, point.y - 12, 28, 32};
}

void Desktop::LayoutTaskbar() {
    m_item_count = 0;
    m_items[m_item_count++] = TaskItem{Rect{}, nullptr, nullptr, true};
    for (std::size_t index = 0; index < m_launcher_count; ++index) {
        TaskItem item{};
        item.launcher = &m_launchers[index];
        // La fenetre representative est la plus haute de l'application.
        for (std::size_t window = m_count; window != 0; --window) {
            if (m_windows[window - 1]->AppId() == aura::kernel::lib::StringView{m_launchers[index].id}) {
                item.window = m_windows[window - 1];
                break;
            }
        }
        m_items[m_item_count++] = item;
    }
    for (std::size_t index = 0; index < m_count && m_item_count < MAX_TASK_ITEMS; ++index) {
        Window* window = m_windows[index];
        bool pinned = false;
        for (std::size_t launcher = 0; launcher < m_launcher_count; ++launcher) {
            if (window->AppId() == aura::kernel::lib::StringView{m_launchers[launcher].id}) {
                pinned = true;
                break;
            }
        }
        if (!pinned) m_items[m_item_count++] = TaskItem{Rect{}, nullptr, window, false};
    }

    const Rect bar = TaskbarRect();
    const auto count = static_cast<std::int32_t>(m_item_count);
    const std::int32_t total = count * TASK_TILE + (count - 1) * TASK_GAP;
    std::int32_t x = bar.x + (bar.width - total) / 2;
    const Rect summary = SummaryRect();
    if (!summary.Empty() && x < summary.Right() + 8) x = summary.Right() + 8;
    if (Tablet() && x < bar.x + 8) x = bar.x + 8;
    const std::int32_t y = bar.y + (bar.height - TASK_TILE) / 2;
    for (std::size_t index = 0; index < m_item_count; ++index) {
        m_items[index].bounds = Rect{x, y, TASK_TILE, TASK_TILE};
        x += TASK_TILE + TASK_GAP;
    }
}

std::size_t Desktop::TaskItemAt(Point point) const {
    for (std::size_t index = 0; index < m_item_count; ++index) {
        if (m_items[index].bounds.Contains(point)) return index;
    }
    return MAX_TASK_ITEMS;
}

Window* Desktop::WindowAt(Point point) const {
    for (std::size_t index = m_count; index != 0; --index) {
        Window* window = m_windows[index - 1];
        if (window != nullptr && window->Visible() && !window->Minimized() &&
            window->Bounds().Contains(point)) {
            return window;
        }
    }
    return nullptr;
}

// ============================================================================
// MENU DEMARRER
// ============================================================================

void Desktop::UpdateMenuResults() {
    m_result_count = 0;
    for (std::size_t index = 0; index < m_launcher_count; ++index) {
        const LauncherEntry& entry = m_launchers[index];
        if (ContainsFolded(aura::kernel::lib::StringView{entry.name}, m_query.View()) ||
            ContainsFolded(aura::kernel::lib::StringView{entry.id}, m_query.View()) ||
            ContainsFolded(aura::kernel::lib::StringView{entry.description}, m_query.View())) {
            m_results[m_result_count++] = index;
        }
    }
    if (m_menu_selection >= m_result_count) {
        m_menu_selection = m_result_count == 0 ? 0 : m_result_count - 1;
    }
}

void Desktop::SetMenuSelection(std::size_t selection) {
    if (m_result_count == 0) return;
    if (selection >= m_result_count) selection = m_result_count - 1;
    if (selection == m_menu_selection) return;
    m_menu_selection = selection;
    InvalidateMenu();
}

bool Desktop::HandleMenuKey(const Event& event) {
    if (event.type == EventType::Text) {
        if (event.codepoint >= 0x20 && event.codepoint != 0x7F && m_query.Size() + 4 < 32) {
            AppendUtf8(m_query, event.codepoint);
            m_menu_selection = 0;
            UpdateMenuResults();
            InvalidateMenu();
        }
        return true;
    }
    if (event.type != EventType::KeyDown) {
        return true;
    }
    std::int32_t columns = (StartMenuRect().width - MENU_PADDING * 2) / MENU_TILE_W;
    if (columns < 1 || !m_query.Empty()) columns = 1;
    if (IsKey(event, Key::Escape)) {
        SetStartMenuOpen(false);
    } else if (IsKey(event, Key::Enter)) {
        if (m_menu_selection < m_result_count) {
            Launch(aura::kernel::lib::StringView{m_launchers[m_results[m_menu_selection]].id});
        }
    } else if (IsKey(event, Key::Backspace)) {
        if (!m_query.Empty()) {
            RemoveLastCharacter(m_query);
            UpdateMenuResults();
            InvalidateMenu();
        }
    } else if (IsKey(event, Key::Right)) {
        SetMenuSelection(m_menu_selection + 1);
    } else if (IsKey(event, Key::Left)) {
        if (m_menu_selection > 0) SetMenuSelection(m_menu_selection - 1);
    } else if (IsKey(event, Key::Down)) {
        SetMenuSelection(m_menu_selection + static_cast<std::size_t>(columns));
    } else if (IsKey(event, Key::Up)) {
        if (m_menu_selection >= static_cast<std::size_t>(columns)) {
            SetMenuSelection(m_menu_selection - static_cast<std::size_t>(columns));
        }
    }
    return true;
}

bool Desktop::HandleMenuMouse(const Event& event) {
    const Point point = event.position;
    std::size_t hover = MAX_LAUNCHERS;
    for (std::size_t slot = 0; slot < m_result_count; ++slot) {
        if (MenuItemRect(slot).Contains(point)) {
            hover = slot;
            break;
        }
    }
    std::int32_t power = -1;
    if (PowerButtonRect(PowerAction::Shutdown).Contains(point)) power = 0;
    if (PowerButtonRect(PowerAction::Restart).Contains(point)) power = 1;
    if (m_callbacks.lock != nullptr && LockButtonRect().Contains(point)) power = 2;
    if (hover != m_menu_hover || power != m_power_hover) {
        m_menu_hover = hover;
        m_power_hover = power;
        InvalidateMenu();
    }
    if (event.type != EventType::MouseDown) {
        return true;
    }
    if (hover != MAX_LAUNCHERS) {
        Launch(aura::kernel::lib::StringView{m_launchers[m_results[hover]].id});
    } else if (power == 2) {
        SetStartMenuOpen(false);
        m_callbacks.lock(m_callbacks.context);
    } else if (power >= 0 && m_callbacks.power != nullptr) {
        const PowerAction action = power == 0 ? PowerAction::Shutdown : PowerAction::Restart;
        SetStartMenuOpen(false);
        m_callbacks.power(m_callbacks.context, action);
    }
    return true;
}

// ============================================================================
// EVENEMENTS
// ============================================================================

void Desktop::SetHotWindow(Window* window, Part part) {
    const Part hot = (part == Part::Minimize || part == Part::Maximize || part == Part::Close)
                         ? part
                         : Part::None;
    if (m_hot_window != window) {
        if (m_hot_window != nullptr && m_hot_window->Hot() != Part::None) {
            m_hot_window->SetHot(Part::None, Part::None);
            Invalidate(m_hot_window->TitleBounds());
        }
        m_hot_window = window;
    }
    if (window != nullptr && window->Hot() != hot) {
        window->SetHot(hot, window->Pressed());
        Invalidate(window->TitleBounds());
    }
}

Desktop::CursorShape Desktop::ShapeFor(Part part) const {
    switch (part) {
    case Part::ResizeLeft:
    case Part::ResizeRight: return CursorShape::ResizeH;
    case Part::ResizeTop:
    case Part::ResizeBottom: return CursorShape::ResizeV;
    case Part::ResizeTopLeft:
    case Part::ResizeBottomRight: return CursorShape::ResizeNWSE;
    case Part::ResizeTopRight:
    case Part::ResizeBottomLeft: return CursorShape::ResizeNESW;
    default: return CursorShape::Arrow;
    }
}

void Desktop::UpdateHover(Point point) {
    LayoutTaskbar();
    const bool on_bar = TaskbarRect().Contains(point);
    const std::size_t hover = on_bar ? TaskItemAt(point) : MAX_TASK_ITEMS;
    const bool show_desktop = on_bar && ShowDesktopRect().Contains(point);
    if (hover != m_hover_item || show_desktop != m_hover_show_desktop) {
        m_hover_item = hover;
        m_hover_show_desktop = show_desktop;
        InvalidateTaskbar();
    }
    Window* window = (on_bar || m_menu_open) ? nullptr : WindowAt(point);
    const Part part = window != nullptr ? window->HitTest(point, Resizable(*window)) : Part::None;
    SetHotWindow(window, part);
    const CursorShape shape = ShapeFor(part);
    if (shape != m_cursor_shape) {
        m_cursor_shape = shape;
        Invalidate(CursorRect(m_cursor));
    }
}

Rect Desktop::SnapTarget(Point point) const {
    // Les bords de l'ecran sous le curseur : chaque ecran a ses ancrages.
    const Rect monitor = MonitorAt(point);
    const Rect area = WorkAreaAt(point);
    if (point.y <= monitor.y + 1) return area;
    if (point.x <= monitor.x + 1) return Rect{area.x, area.y, area.width / 2, area.height};
    if (point.x >= monitor.Right() - 2) {
        return Rect{area.x + area.width / 2, area.y, area.width - area.width / 2, area.height};
    }
    return Rect{};
}

void Desktop::BeginDrag(Window& window, Part part, Point point) {
    if (Tablet()) return;
    if (part == Part::Caption && (window.Maximized() || window.Snapped())) {
        // Decrocher une fenetre agrandie : elle reprend sa taille flottante,
        // centree sous le curseur dans la meme proportion qu'avant.
        const Rect current = window.Bounds();
        const Rect restore = window.RestoreBounds();
        const std::int32_t ratio = current.width > 0 ? ((point.x - current.x) * restore.width) /
                                                           current.width
                                                     : restore.width / 2;
        Invalidate(window.FrameBounds());
        window.Restore();
        SetGeometry(window, Rect{point.x - ratio, current.y, restore.width, restore.height}, true);
    }
    m_drag = part == Part::Caption ? DragKind::Move : DragKind::Resize;
    m_drag_window = &window;
    m_drag_part = part;
    m_drag_origin = point;
    m_drag_start = window.Bounds();
}

void Desktop::UpdateDrag(Point point) {
    Window* window = m_drag_window;
    if (window == nullptr) return;
    const std::int32_t dx = point.x - m_drag_origin.x;
    const std::int32_t dy = point.y - m_drag_origin.y;
    Rect bounds = m_drag_start;
    const Rect area = WorkArea();

    if (m_drag == DragKind::Move) {
        bounds.x += dx;
        bounds.y += dy;
        // La barre de titre reste atteignable, sur n'importe quel ecran.
        const std::int32_t canvas_width = m_canvas != nullptr ? m_canvas->Width() : area.Right();
        const std::int32_t canvas_height = m_canvas != nullptr ? m_canvas->Height() : area.Bottom();
        if (bounds.y < 0) bounds.y = 0;
        if (bounds.y > canvas_height - m_theme.taskbar_height - Window::TITLE_HEIGHT) {
            bounds.y = canvas_height - m_theme.taskbar_height - Window::TITLE_HEIGHT;
        }
        if (bounds.Right() < 96) bounds.x = 96 - bounds.width;
        if (bounds.x > canvas_width - 96) bounds.x = canvas_width - 96;
        const Rect target = SnapTarget(point);
        if (!(target == m_snap_preview)) {
            Invalidate(m_snap_preview.Expand(4));
            m_snap_preview = target;
            Invalidate(m_snap_preview.Expand(4));
        }
    } else {
        const Part part = m_drag_part;
        const bool left = part == Part::ResizeLeft || part == Part::ResizeTopLeft ||
                          part == Part::ResizeBottomLeft;
        const bool right = part == Part::ResizeRight || part == Part::ResizeTopRight ||
                           part == Part::ResizeBottomRight;
        const bool top = part == Part::ResizeTop || part == Part::ResizeTopLeft ||
                         part == Part::ResizeTopRight;
        const bool bottom = part == Part::ResizeBottom || part == Part::ResizeBottomLeft ||
                            part == Part::ResizeBottomRight;
        if (left) {
            std::int32_t x = bounds.x + dx;
            if (x > bounds.Right() - Window::MIN_WIDTH) x = bounds.Right() - Window::MIN_WIDTH;
            bounds.width = bounds.Right() - x;
            bounds.x = x;
        }
        if (right) {
            bounds.width += dx;
            if (bounds.width < Window::MIN_WIDTH) bounds.width = Window::MIN_WIDTH;
        }
        if (top) {
            std::int32_t y = bounds.y + dy;
            if (y < area.y) y = area.y;
            if (y > bounds.Bottom() - Window::MIN_HEIGHT) y = bounds.Bottom() - Window::MIN_HEIGHT;
            bounds.height = bounds.Bottom() - y;
            bounds.y = y;
        }
        if (bottom) {
            bounds.height += dy;
            if (bounds.height < Window::MIN_HEIGHT) bounds.height = Window::MIN_HEIGHT;
        }
    }
    if (!(bounds == window->Bounds())) {
        // Pendant le geste, le compositeur etire l'ancienne surface ; la
        // nouvelle taille n'est annoncee a l'application qu'au relachement.
        SetGeometry(*window, bounds, false);
    }
}

void Desktop::EndDrag(Point point) {
    (void)point;
    Window* window = m_drag_window;
    const DragKind kind = m_drag;
    m_drag = DragKind::None;
    m_drag_window = nullptr;
    if (window == nullptr) return;
    if (kind == DragKind::Move) {
        if (!m_snap_preview.Empty()) {
            Invalidate(window->FrameBounds());
            if (m_snap_preview == WorkAreaAt(CenterOf(m_snap_preview))) {
                window->Maximize(m_snap_preview);
            } else {
                window->Snap(m_snap_preview);
            }
            Invalidate(window->FrameBounds());
            Invalidate(m_snap_preview.Expand(4));
            m_snap_preview = Rect{};
            NotifyResized(*window);
        }
        return;
    }
    NotifyResized(*window);
}

void Desktop::ActivateTaskItem(const TaskItem& item) {
    if (item.start) {
        SetStartMenuOpen(!m_menu_open);
        return;
    }
    if (item.window == nullptr) {
        if (item.launcher != nullptr) Launch(aura::kernel::lib::StringView{item.launcher->id});
        return;
    }
    if (item.window == m_focused && !item.window->Minimized()) {
        Minimize(*item.window);
    } else {
        Focus(*item.window);
    }
}

void Desktop::CycleWindows() {
    // La fenetre la plus basse remonte au premier plan : des Alt+Tab
    // successifs font le tour de toutes les fenetres, reduites comprises.
    if (m_count < 2 && (m_count == 0 || !m_windows[0]->Minimized())) return;
    Focus(*m_windows[0]);
}

bool Desktop::HandleMouse(const Event& event) {
    Point point = event.position;
    if (m_canvas != nullptr) {
        if (point.x < 0) point.x = 0;
        if (point.y < 0) point.y = 0;
        if (point.x >= m_canvas->Width()) point.x = m_canvas->Width() - 1;
        if (point.y >= m_canvas->Height()) point.y = m_canvas->Height() - 1;
    }
    if (point.x != m_cursor.x || point.y != m_cursor.y) {
        SetCursor(point);
    }
    m_buttons = event.buttons;
    Event local = event;
    local.position = point;

    switch (event.type) {
    case EventType::MouseMove:
        if (m_drag != DragKind::None) {
            UpdateDrag(point);
            return true;
        }
        if (m_button_window != nullptr) {
            const Part part = m_button_window->HitTest(point, false);
            const Part hot = part == m_button_part ? part : Part::None;
            if (m_button_window->Hot() != hot) {
                m_button_window->SetHot(hot, m_button_part);
                Invalidate(m_button_window->TitleBounds());
            }
            return true;
        }
        if (m_capture != nullptr) {
            return m_capture->OnEvent(local);
        }
        if (m_menu_open && StartMenuRect().Contains(point)) {
            UpdateHover(point);
            return HandleMenuMouse(local);
        }
        UpdateHover(point);
        if (m_hot_window != nullptr &&
            m_hot_window->HitTest(point, Resizable(*m_hot_window)) == Part::Client) {
            return m_hot_window->OnEvent(local);
        }
        return false;

    case EventType::MouseDown: {
        LayoutTaskbar();
        if (m_menu_open) {
            if (StartMenuRect().Contains(point)) {
                return HandleMenuMouse(local);
            }
            const std::size_t item = TaskItemAt(point);
            SetStartMenuOpen(false);
            // Un clic sur le bouton Demarrer ferme le menu sans le rouvrir.
            if (item < m_item_count && !m_items[item].start && TaskbarRect().Contains(point)) {
                ActivateTaskItem(m_items[item]);
            }
            return true;
        }
        if (TaskbarRect().Contains(point)) {
            const std::size_t item = TaskItemAt(point);
            if (item < m_item_count) {
                ActivateTaskItem(m_items[item]);
            } else if (ShowDesktopRect().Contains(point)) {
                bool any_visible = false;
                for (std::size_t index = 0; index < m_count; ++index) {
                    any_visible = any_visible || !m_windows[index]->Minimized();
                }
                for (std::size_t index = 0; index < m_count; ++index) {
                    if (any_visible) {
                        Minimize(*m_windows[index]);
                    } else {
                        m_windows[index]->SetMinimized(false);
                        Invalidate(m_windows[index]->FrameBounds());
                    }
                }
                if (!any_visible) FocusTopmost();
                InvalidateTaskbar();
            }
            return true;
        }
        Window* window = WindowAt(point);
        if (window == nullptr) {
            return false;
        }
        Focus(*window);
        const Part part = window->HitTest(point, Resizable(*window));
        switch (part) {
        case Part::Client:
            m_capture = window;
            return window->OnEvent(local);
        case Part::Caption:
            if (m_last_caption_window == window &&
                m_now - m_last_caption_click <= DOUBLE_CLICK_MS) {
                m_last_caption_window = nullptr;
                ToggleMaximize(*window);
                return true;
            }
            m_last_caption_window = window;
            m_last_caption_click = m_now;
            BeginDrag(*window, part, point);
            return true;
        case Part::Minimize:
        case Part::Maximize:
        case Part::Close:
            m_button_window = window;
            m_button_part = part;
            window->SetHot(part, part);
            Invalidate(window->TitleBounds());
            return true;
        case Part::None:
            return false;
        default:
            BeginDrag(*window, part, point);
            return true;
        }
    }

    case EventType::MouseUp:
        if (m_drag != DragKind::None) {
            EndDrag(point);
            return true;
        }
        if (m_button_window != nullptr) {
            Window* window = m_button_window;
            const Part part = m_button_part;
            m_button_window = nullptr;
            m_button_part = Part::None;
            window->SetHot(Part::None, Part::None);
            Invalidate(window->TitleBounds());
            if (window->HitTest(point, false) == part) {
                if (part == Part::Minimize) {
                    Minimize(*window);
                } else if (part == Part::Maximize) {
                    ToggleMaximize(*window);
                } else {
                    window->RequestClose();
                }
            }
            return true;
        }
        if (m_capture != nullptr) {
            Window* window = m_capture;
            m_capture = nullptr;
            return window->OnEvent(local);
        }
        return false;

    case EventType::Wheel: {
        if (m_menu_open) return true;
        Window* window = WindowAt(point);
        if (window != nullptr && window->HitTest(point, false) == Part::Client) {
            return window->OnEvent(local);
        }
        return false;
    }

    default:
        return false;
    }
}

bool Desktop::HandleKey(const Event& event) {
    const bool super_key = IsKey(event, Key::LeftGui) || IsKey(event, Key::RightGui);
    if (event.type == EventType::KeyDown) {
        if (super_key) {
            m_super_down = true;
            m_super_used = false;
            return true;
        }
        if (m_super_down) {
            m_super_used = true;
            Window* window = m_focused;
            const Rect area = window != nullptr ? WorkAreaAt(CenterOf(window->Bounds())) : WorkArea();
            if (IsKey(event, Key::Up) && window != nullptr && !window->Maximized()) {
                ToggleMaximize(*window);
            } else if (IsKey(event, Key::Down) && window != nullptr) {
                if (window->Maximized() || window->Snapped()) {
                    ToggleMaximize(*window);
                } else {
                    Minimize(*window);
                }
            } else if ((IsKey(event, Key::Left) || IsKey(event, Key::Right)) && window != nullptr &&
                       !Tablet()) {
                Invalidate(window->FrameBounds());
                const bool left = IsKey(event, Key::Left);
                window->Snap(Rect{left ? area.x : area.x + area.width / 2, area.y, area.width / 2,
                                  area.height});
                Invalidate(window->FrameBounds());
                NotifyResized(*window);
            } else if (event.key == static_cast<std::uint32_t>('d')) {
                for (std::size_t index = 0; index < m_count; ++index) Minimize(*m_windows[index]);
            } else if (event.key == static_cast<std::uint32_t>('e')) {
                Launch("explorer");
            } else if (event.key == static_cast<std::uint32_t>('l') && m_callbacks.lock != nullptr) {
                m_super_down = false;
                m_callbacks.lock(m_callbacks.context);
            }
            return true;
        }
        if (event.alt && IsKey(event, Key::Tab)) {
            CycleWindows();
            return true;
        }
        if (event.alt && IsKey(event, Key::F4)) {
            if (m_focused != nullptr) m_focused->RequestClose();
            return true;
        }
        if (event.control && event.alt && event.key == static_cast<std::uint32_t>('t')) {
            Launch("terminal");
            return true;
        }
    } else if (event.type == EventType::KeyUp && super_key) {
        m_super_down = false;
        if (!m_super_used) SetStartMenuOpen(!m_menu_open);
        return true;
    }

    if (m_menu_open) {
        return HandleMenuKey(event);
    }
    if (m_focused != nullptr && !m_focused->Minimized()) {
        return m_focused->OnEvent(event);
    }
    return false;
}

void Desktop::SetOverlay(Overlay* overlay) {
    m_overlay = overlay;
    // Rien ne doit survivre d'une interaction commencee sur le bureau.
    m_menu_open = false;
    m_drag = DragKind::None;
    m_drag_window = nullptr;
    m_capture = nullptr;
    m_button_window = nullptr;
    m_snap_preview = Rect{};
    m_super_down = false;
    m_alt_down = false;
    if (m_cursor_shape != CursorShape::Arrow) m_cursor_shape = CursorShape::Arrow;
    InvalidateAll();
}

void Desktop::PrepareWallpaper() {
    if (m_canvas == nullptr || !m_wallpaper_dirty) return;
    m_wallpaper_dirty = false;
    RenderWallpaper();
    InvalidateAll();
}

bool Desktop::Handle(const Event& event) {
    if (m_overlay != nullptr) {
        const bool mouse = event.type == EventType::MouseMove || event.type == EventType::MouseDown ||
                           event.type == EventType::MouseUp || event.type == EventType::Wheel;
        if (mouse && (event.position.x != m_cursor.x || event.position.y != m_cursor.y)) {
            SetCursor(event.position);
        }
        return m_overlay->Handle(event);
    }
    switch (event.type) {
    case EventType::MouseMove:
    case EventType::MouseDown:
    case EventType::MouseUp:
    case EventType::Wheel:
        return HandleMouse(event);
    case EventType::KeyDown:
    case EventType::KeyUp:
    case EventType::Text:
        return HandleKey(event);
    default:
        return false;
    }
}

// ============================================================================
// DESSIN
// ============================================================================

void Desktop::Compose(gfx::Damage& presented) {
    if (m_canvas == nullptr || !m_damage.Pending()) {
        return;
    }
    // Fond d'ecran perime (taille, ecrans, style) : un seul calcul, ici,
    // quelle que soit la suite de changements qui l'a invalide.
    // Une couche opaque (ecran de demarrage) n'en a pas besoin : le calcul
    // attend l'etape qui le demande ou la premiere image qui l'affiche.
    if (m_wallpaper_dirty && (m_overlay == nullptr || !m_overlay->Opaque())) {
        m_wallpaper_dirty = false;
        RenderWallpaper();
        m_damage.AddAll();
    }
    const Rect screen{0, 0, m_canvas->Width(), m_canvas->Height()};
    LayoutTaskbar();
    if (m_damage.Full()) {
        m_canvas->ClearClipRect();
        DrawScene();
        presented.AddAll();
    } else {
        for (std::size_t index = 0; index < m_damage.Count(); ++index) {
            const Rect rect = Rect::Intersection(m_damage.At(index), screen);
            if (rect.Empty()) continue;
            m_canvas->PushClip(rect);
            DrawScene();
            m_canvas->PopClip();
            presented.Add(rect);
        }
    }
    m_damage.Clear();
}

void Desktop::Draw() {
    InvalidateAll();
    gfx::Damage ignored;
    Compose(ignored);
}

void Desktop::DrawScene() {
    const Rect clip = m_canvas->ClipRect();
    if (m_overlay != nullptr) {
        if (!m_overlay->Opaque()) {
            DrawBackground();
            // Voile : le fond reste reconnaissable, le texte lisible.
            m_canvas->FillRect(Rect{0, 0, m_canvas->Width(), m_canvas->Height()},
                               gfx::Color::Rgba(6, 10, 18, 150));
        }
        m_overlay->Draw(*m_canvas, m_theme, PrimaryMonitor());
        // Pas de curseur sur l'ecran de demarrage (couche opaque) : c'est
        // l'image du noyau, ou il n'y en a pas. Il apparait avec la connexion.
        if (!m_overlay->Opaque()) DrawCursor();
        return;
    }
    DrawBackground();
    for (std::size_t index = 0; index < m_count; ++index) {
        Window* window = m_windows[index];
        if (window != nullptr && window->Visible() && !window->Minimized() &&
            window->FrameBounds().Intersects(clip)) {
            window->Draw(*m_canvas, m_theme);
        }
    }
    DrawSnapPreview();
    if (TaskbarRect().Intersects(clip)) DrawTaskbar();
    if (m_menu_open && StartMenuRect().Expand(32).Intersects(clip)) DrawStartMenu();
    if (m_toast_visible && ToastRect().Expand(24).Intersects(clip)) DrawToast();
    DrawCursor();
}

void Desktop::DrawBackground() {
    const Rect screen{0, 0, m_canvas->Width(), m_canvas->Height()};
    if (m_wallpaper_ready) {
        m_canvas->DrawPixels(m_wallpaper, screen.width, screen.height, screen);
    } else {
        m_canvas->FillGradient(screen, m_theme.palette.background, m_theme.palette.background_alt);
    }
}

void Desktop::DrawSnapPreview() {
    if (m_snap_preview.Empty()) return;
    const Rect preview = m_snap_preview.Inset(8);
    m_canvas->FillRoundedRect(preview, 10, m_theme.palette.accent.WithAlpha(60));
    m_canvas->DrawRoundedRect(preview, 10, m_theme.palette.accent.WithAlpha(180), 2);
}

void Desktop::DrawTaskbar() {
    const Rect bar = TaskbarRect();
    // Effet « acrylique » : la barre laisse transparaitre le fond.
    m_canvas->FillRect(bar, m_theme.palette.surface.WithAlpha(Tablet() ? 240 : 214));
    m_canvas->FillRect(Rect{bar.x, bar.y, bar.width, 1}, m_theme.palette.border.WithAlpha(200));

    const Rect summary = SummaryRect();
    if (!summary.Empty()) {
        aura::kernel::lib::BasicText<64> text;
        text.AppendUnsigned(m_processes);
        text.Append(" taches - ");
        text.AppendUnsigned(m_free_mib);
        text.Append(" Mio libres");
        // Deux lignes centrees dans la barre, espacees selon la police systeme.
        const std::int32_t line = gfx::Canvas::LineHeight(1);
        const std::int32_t spare = bar.height - (2 * line + 2);
        const std::int32_t top = bar.y + (spare > 4 ? spare / 2 : 2);
        const std::int32_t second = top + line + 2;
        m_canvas->DrawTextClipped(summary, summary.x + 8, top, text.View(),
                                  m_theme.palette.text_dim);
        aura::kernel::lib::BasicText<32> devices;
        devices.AppendUnsigned(m_devices);
        devices.Append(" periph.");
        // La jauge cede la place au compteur de peripheriques, plus large
        // avec une police proportionnelle ou plus haute.
        std::int32_t gauge_width = summary.width - 26 - gfx::Canvas::TextWidth(devices.View());
        if (gauge_width > 150) gauge_width = 150;
        if (gauge_width < 40) gauge_width = 40;
        const Rect gauge{summary.x + 8, second + line / 2 - 2, gauge_width, 4};
        m_canvas->FillRoundedRect(gauge, 2, m_theme.palette.track);
        if (m_total_mib > 0) {
            const std::uint64_t used = m_total_mib > m_free_mib ? m_total_mib - m_free_mib : 0;
            const auto width = static_cast<std::int32_t>(
                (used * static_cast<std::uint64_t>(gauge_width)) / m_total_mib);
            m_canvas->FillRoundedRect(Rect{gauge.x, gauge.y, width < 4 ? 4 : width, 4}, 2,
                                      width * 5 > gauge_width * 4 ? m_theme.palette.warning
                                                                  : m_theme.palette.success);
        }
        m_canvas->DrawTextClipped(summary, gauge.Right() + 10, second, devices.View(),
                                  m_theme.palette.text_dim);
    }

    for (std::size_t index = 0; index < m_item_count; ++index) {
        DrawTaskItem(m_items[index], index == m_hover_item);
    }
    DrawTray();

    const Rect show = ShowDesktopRect();
    m_canvas->FillRect(Rect{show.x, show.y + 12, 1, show.height - 24}, m_theme.palette.border);
    if (m_hover_show_desktop) {
        m_canvas->FillRect(Rect{show.x + 1, show.y, show.width - 1, show.height},
                           m_theme.palette.surface_hover);
    }
}

void Desktop::DrawTaskItem(const TaskItem& item, bool hovered) {
    const Rect tile = item.bounds;
    const Window* window = item.window;
    const bool running = window != nullptr;
    const bool focused = running && window == m_focused && !window->Minimized();
    const bool pressed = item.start && m_menu_open;
    if (hovered || focused || pressed) {
        m_canvas->FillRoundedRect(tile, 6,
                                  m_theme.palette.surface_hover.WithAlpha(focused || pressed ? 230 : 160));
    }
    const Rect icon{tile.x + 8, tile.y + 7, 28, 28};
    if (item.start) {
        icons::DrawLogo(*m_canvas, icon, m_theme);
        return;
    }
    const aura::kernel::lib::StringView id = item.launcher != nullptr ? aura::kernel::lib::StringView{item.launcher->id}
                                : (!window->AppId().Empty() ? window->AppId() : window->Title());
    icons::DrawApp(*m_canvas, icon, id, m_theme);
    if (running) {
        const std::int32_t width = focused ? 16 : 6;
        m_canvas->FillRoundedRect(Rect{tile.x + (tile.width - width) / 2, tile.Bottom() - 4, width, 3},
                                  1, focused ? m_theme.palette.accent : m_theme.palette.text_dim);
    }
}

void Desktop::DrawTray() {
    const Rect tray = TrayRect();
    const std::int32_t right = tray.Right() - 12;
    const bool two_lines = !m_date.Empty();
    const std::int32_t time_width = gfx::Canvas::TextWidth(m_clock.View());
    const std::int32_t date_width = gfx::Canvas::TextWidth(m_date.View());
    const std::int32_t widest = time_width > date_width ? time_width : date_width;
    const std::int32_t line = gfx::Canvas::LineHeight(1);
    const std::int32_t used = two_lines ? 2 * line + 2 : line;
    const std::int32_t top = tray.y + (tray.height > used ? (tray.height - used) / 2 : 0);
    m_canvas->DrawText(right - time_width, top, m_clock.View(), m_theme.palette.text);
    if (two_lines) {
        m_canvas->DrawText(right - date_width, top + line + 2, m_date.View(),
                           m_theme.palette.text_dim);
    }
    // Voyant des services, a gauche de l'horloge.
    m_canvas->FillCircle(Point{right - widest - 16, tray.y + tray.height / 2}, 4,
                         m_theme.palette.success);
}

void Desktop::DrawStartMenu() {
    const Rect menu = StartMenuRect();
    m_canvas->DrawShadow(menu, 12, 26, 10, gfx::Color::Rgba(0, 0, 0, 150));
    m_canvas->FillRoundedRect(menu, 12, m_theme.palette.surface.WithAlpha(248));
    m_canvas->DrawRoundedRect(menu, 12, m_theme.palette.border);

    // Recherche.
    const Rect search = SearchRect();
    m_canvas->FillRoundedRect(search, 20, m_theme.palette.background_alt);
    m_canvas->DrawRoundedRect(search, 20, m_theme.palette.accent.WithAlpha(m_query.Empty() ? 60 : 200));
    icons::Draw(*m_canvas, Glyph::Search, Rect{search.x + 12, search.y + 10, 20, 20},
                m_theme.palette.text_dim);
    const Rect text_area{search.x + 42, search.y, search.width - 56, search.height};
    if (m_query.Empty()) {
        m_canvas->DrawTextClipped(text_area, text_area.x, search.y + 12,
                                  "Rechercher une application", m_theme.palette.text_dim);
    } else {
        m_canvas->DrawTextClipped(text_area, text_area.x, search.y + 12, m_query.View(),
                                  m_theme.palette.text);
        const std::int32_t caret = text_area.x + gfx::Canvas::TextWidth(m_query.View()) + 1;
        m_canvas->FillRect(Rect{caret, search.y + 11, 2, 18}, m_theme.palette.accent);
    }

    // Section.
    const std::int32_t section_y = search.Bottom() + 18;
    const aura::kernel::lib::StringView heading = m_query.Empty() ? "Applications" : "Resultats";
    m_canvas->DrawText(menu.x + MENU_PADDING, section_y, heading, m_theme.palette.text);
    m_canvas->DrawText(menu.x + MENU_PADDING + 1, section_y, heading, m_theme.palette.text);

    const Rect footer{menu.x, menu.Bottom() - MENU_FOOTER, menu.width, MENU_FOOTER};
    m_canvas->PushClip(Rect{menu.x, section_y + 24, menu.width, footer.y - section_y - 28});
    for (std::size_t slot = 0; slot < m_result_count; ++slot) {
        const LauncherEntry& entry = m_launchers[m_results[slot]];
        const Rect item = MenuItemRect(slot);
        const bool hot = slot == m_menu_hover || slot == m_menu_selection;
        if (hot) {
            m_canvas->FillRoundedRect(item, 8, m_theme.palette.surface_hover);
            if (slot == m_menu_selection) {
                m_canvas->DrawRoundedRect(item, 8, m_theme.palette.accent.WithAlpha(110));
            }
        }
        if (m_query.Empty()) {
            icons::DrawApp(*m_canvas, Rect{item.x + (item.width - 44) / 2, item.y + 10, 44, 44},
                           aura::kernel::lib::StringView{entry.id}, m_theme);
            // Nom centre ; trop long, il est coupe avec des points de suspension.
            aura::kernel::lib::BasicText<48> name;
            name.Assign(aura::kernel::lib::StringView{entry.name});
            const auto fits = static_cast<std::size_t>((item.width - 8) / 8);
            if (name.Size() > fits && fits > 3) {
                aura::kernel::lib::BasicText<48> cut;
                cut.Assign(name.View().Sub(0, fits - 2));
                cut.Append("..");
                name.Assign(cut.View());
            }
            const std::int32_t width = gfx::Canvas::TextWidth(name.View());
            m_canvas->DrawTextClipped(item.Inset(2), item.x + (item.width - width) / 2,
                                      item.y + 64, name.View(), m_theme.palette.text);
        } else {
            icons::DrawApp(*m_canvas, Rect{item.x + 10, item.y + 9, 36, 36},
                           aura::kernel::lib::StringView{entry.id}, m_theme);
            m_canvas->DrawTextClipped(item, item.x + 58, item.y + 9, aura::kernel::lib::StringView{entry.name},
                                      m_theme.palette.text);
            m_canvas->DrawTextClipped(item.Inset(2), item.x + 58, item.y + 29,
                                      aura::kernel::lib::StringView{entry.description}, m_theme.palette.text_dim);
        }
    }
    if (m_result_count == 0) {
        const aura::kernel::lib::StringView none = "Aucune application ne correspond";
        m_canvas->DrawText(menu.x + (menu.width - gfx::Canvas::TextWidth(none)) / 2,
                           section_y + 60, none, m_theme.palette.text_dim);
    }
    m_canvas->PopClip();

    // Pied : utilisateur et alimentation.
    m_canvas->FillRect(Rect{footer.x + 1, footer.y, footer.width - 2, 1}, m_theme.palette.border);
    // Utilisateur de la session : son avatar et son nom, comme a la connexion.
    const Point avatar{footer.x + MENU_PADDING + 16, footer.y + MENU_FOOTER / 2};
    security::AccountInfo user;
    if (security::CurrentUser(user)) {
        avatar::Draw(*m_canvas, Rect{avatar.x - 16, avatar.y - 16, 32, 32}, user);
        m_canvas->DrawText(avatar.x + 26, avatar.y - 8, aura::kernel::lib::StringView{user.display},
                           m_theme.palette.text);
    } else {
        avatar::DrawPreset(*m_canvas, Rect{avatar.x - 16, avatar.y - 16, 32, 32}, 0, "?");
        m_canvas->DrawText(avatar.x + 26, avatar.y - 8, "Aucune session", m_theme.palette.text_dim);
    }
    if (m_callbacks.lock != nullptr) {
        const Rect lock = LockButtonRect();
        const bool hot = m_power_hover == 2;
        if (hot) m_canvas->FillRoundedRect(lock, 8, m_theme.palette.surface_hover);
        icons::Draw(*m_canvas, Glyph::Lock, lock.Inset(10),
                    hot ? m_theme.palette.text : m_theme.palette.text_dim);
    }
    const PowerAction actions[2] = {PowerAction::Restart, PowerAction::Shutdown};
    for (const PowerAction action : actions) {
        const Rect button = PowerButtonRect(action);
        const bool hot = m_power_hover == (action == PowerAction::Shutdown ? 0 : 1);
        if (hot) m_canvas->FillRoundedRect(button, 8, m_theme.palette.surface_hover);
        icons::Draw(*m_canvas, action == PowerAction::Shutdown ? Glyph::Power : Glyph::Restart,
                    button.Inset(10), hot ? m_theme.palette.text : m_theme.palette.text_dim);
    }
}

void Desktop::DrawToast() {
    const Rect toast = ToastRect();
    m_canvas->DrawShadow(toast, 10, 18, 6, gfx::Color::Rgba(0, 0, 0, 130));
    m_canvas->FillRoundedRect(toast, 10, m_theme.palette.surface);
    m_canvas->DrawRoundedRect(toast, 10, m_theme.palette.border);
    m_canvas->FillRoundedRect(Rect{toast.x + 8, toast.y + 14, 3, toast.height - 28}, 1,
                              m_theme.palette.accent);
    icons::Draw(*m_canvas, Glyph::Info, Rect{toast.x + 20, toast.y + 14, 20, 20},
                m_theme.palette.accent);
    m_canvas->DrawText(toast.x + 50, toast.y + 14, "AuraOS", m_theme.palette.text);
    m_canvas->DrawTextClipped(toast.Inset(8), toast.x + 50, toast.y + 36, m_notification.View(),
                              m_theme.palette.text_dim);
}

void Desktop::DrawCursor() {
    if (!m_cursor_visible) return;
    const Point p = m_cursor;
    if (m_cursor_shape == CursorShape::Arrow) {
        for (std::int32_t row = 0; row < static_cast<std::int32_t>(sizeof(ARROW) / sizeof(ARROW[0]));
             ++row) {
            const char* line = ARROW[row];
            for (std::int32_t column = 0; line[column] != '\0'; ++column) {
                if (line[column] == 'X') {
                    m_canvas->FillRect(Rect{p.x + column, p.y + row, 1, 1}, gfx::Color::Rgb(0x101010));
                } else if (line[column] == 'o') {
                    m_canvas->FillRect(Rect{p.x + column, p.y + row, 1, 1}, gfx::Color::Rgb(0xFFFFFF));
                }
            }
        }
        return;
    }
    // Curseurs de redimensionnement : double fleche centree sur le point.
    Point a{};
    Point b{};
    switch (m_cursor_shape) {
    case CursorShape::ResizeH: a = {p.x - 8, p.y}; b = {p.x + 8, p.y}; break;
    case CursorShape::ResizeV: a = {p.x, p.y - 8}; b = {p.x, p.y + 8}; break;
    case CursorShape::ResizeNWSE: a = {p.x - 6, p.y - 6}; b = {p.x + 6, p.y + 6}; break;
    default: a = {p.x + 6, p.y - 6}; b = {p.x - 6, p.y + 6}; break;
    }
    const std::int32_t ux = b.x > a.x ? 1 : (b.x < a.x ? -1 : 0);
    const std::int32_t uy = b.y > a.y ? 1 : (b.y < a.y ? -1 : 0);
    // Branches des pointes : perpendiculaires au trait, repliees vers l'interieur.
    const Point a1{a.x + 4 * ux - 4 * uy, a.y + 4 * uy + 4 * ux};
    const Point a2{a.x + 4 * ux + 4 * uy, a.y + 4 * uy - 4 * ux};
    const Point b1{b.x - 4 * ux - 4 * uy, b.y - 4 * uy + 4 * ux};
    const Point b2{b.x - 4 * ux + 4 * uy, b.y - 4 * uy - 4 * ux};
    for (int pass = 0; pass < 2; ++pass) {
        const auto stroke = pass == 0 ? &CursorStroke : &CursorCore;
        stroke(*m_canvas, a, b);
        stroke(*m_canvas, a, a1);
        stroke(*m_canvas, a, a2);
        stroke(*m_canvas, b, b1);
        stroke(*m_canvas, b, b2);
    }
}

} /* namespace aura::ui */
