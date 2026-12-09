#include "service/protocol.hpp"
#include "service/services.hpp"

#include "hal/rtc.hpp"
#include "gfx/display_layout.hpp"
#include "hal/timer.hpp"
#include "input/event.hpp"
#include "kernel/console.hpp"
#include "proc/process.hpp"
#include "app/application.hpp"
#include "config/settings.hpp"
#include "gfx/frame.hpp"
#include "runtime/host.hpp"
#include "runtime/input_state.hpp"
#include "sched/runtime.hpp"
#include "shell/session.hpp"
#include "sys/abi.hpp"
#include "ui/desktop.hpp"
#include "ui/widgets.hpp"

namespace aura::service {

namespace {

    constinit Registry g_registry{};
    constinit bool g_started = false;

    constexpr std::int32_t MAX_LOGICAL_WIDTH = 1920;
    constexpr std::int32_t MAX_LOGICAL_HEIGHT = 1080;

    /// Tampon de composition statique : il n'y a qu'un ecran, et le reserver
    /// en .bss evite de dependre du chemin des grandes allocations a chaque
    /// demarrage du compositeur. Le fichier binaire n'en grossit pas.
    alignas(16) std::uint32_t g_composition[
        static_cast<std::size_t>(MAX_LOGICAL_WIDTH) * MAX_LOGICAL_HEIGHT]{};

    constexpr std::size_t MAX_APP_WINDOWS = app::MAX_SESSIONS;
    static_assert(MAX_APP_WINDOWS <= ui::Desktop::MAX_WINDOWS,
                  "Le bureau doit pouvoir accueillir toutes les sessions applicatives.");

    struct AppWindow {
        bool used = false;
        ui::Window* window = nullptr;
        ui::SurfaceView* view = nullptr;
        kernel::proc::Pid pid{};
        std::int32_t surface_width = 0;
        std::int32_t surface_height = 0;
        const std::uint32_t* draw_sequence = nullptr;
    };

    alignas(ui::Window) std::uint8_t g_app_window_storage[MAX_APP_WINDOWS][
        sizeof(ui::Window)]{};
    alignas(ui::SurfaceView) std::uint8_t g_surface_view_storage[MAX_APP_WINDOWS][
        sizeof(ui::SurfaceView)]{};
    alignas(ui::Desktop) std::uint8_t g_desktop_storage[sizeof(ui::Desktop)]{};
    alignas(runtime::RuntimeHost) std::uint8_t g_host_storage[sizeof(runtime::RuntimeHost)]{};
    alignas(shell::Session) std::uint8_t g_session_storage[sizeof(shell::Session)]{};
    alignas(shell::lang::Interpreter) std::uint8_t g_interpreter_storage[
        sizeof(shell::lang::Interpreter)]{};
    AppWindow g_app_windows[MAX_APP_WINDOWS]{};
    ui::Desktop* g_desktop = nullptr;
    std::int32_t g_logical_width = 800;
    std::int32_t g_logical_height = 600;
    bool g_launcher_open = false;

    constexpr std::int32_t LAUNCHER_WIDTH = 240;
    constexpr std::int32_t LAUNCHER_ROW = 34;
    constexpr std::int32_t LAUNCHER_PADDING = 8;

    [[nodiscard]] gfx::Rect<std::int32_t> LauncherPanel() {
        const std::int32_t count = static_cast<std::int32_t>(app::Count());
        const std::int32_t height = LAUNCHER_PADDING * 2 +
                                    (count > 0 ? count : 1) * LAUNCHER_ROW;
        const std::int32_t taskbar = ui::Theme::Dark().taskbar_height;
        return gfx::Rect<std::int32_t>{12, g_logical_height - taskbar - height - 8,
                         LAUNCHER_WIDTH, height};
    }

    [[nodiscard]] bool LauncherButton(gfx::Point<std::int32_t> point) {
        const std::int32_t taskbar = ui::Theme::Dark().taskbar_height;
        return gfx::Rect<std::int32_t>{12, g_logical_height - taskbar + 8, 40, 28}
            .Contains(point);
    }

    void DrawLauncher(gfx::Canvas& canvas, const ui::Theme& theme) {
        if (!g_launcher_open) return;
        const gfx::Rect<std::int32_t> panel = LauncherPanel();
        canvas.FillRectBlend(gfx::Rect<std::int32_t>{panel.x + 4, panel.y + 6, panel.width,
                                       panel.height},
                             theme.palette.shadow);
        canvas.FillRoundedRect(panel, 10, theme.palette.surface);
        canvas.DrawRoundedRect(panel, 10, theme.palette.border);
        for (std::size_t index = 0; index < app::Count(); ++index) {
            const app::Descriptor* descriptor = app::At(index);
            if (descriptor == nullptr) continue;
            const gfx::Rect<std::int32_t> row{
                panel.x + LAUNCHER_PADDING,
                panel.y + LAUNCHER_PADDING +
                    static_cast<std::int32_t>(index) * LAUNCHER_ROW,
                panel.width - LAUNCHER_PADDING * 2, LAUNCHER_ROW - 4};
            canvas.FillRoundedRect(row, 6, theme.palette.surface_alt);
            canvas.DrawText(row.x + 10, row.y + 4, descriptor->name,
                            theme.palette.text);
            canvas.DrawTextClipped(gfx::Rect<std::int32_t>{row.x + 10, row.y + 20,
                                             row.width - 20, 14},
                                   row.x + 10, row.y + 20,
                                   descriptor->description,
                                   theme.palette.text_dim);
        }
    }

    [[nodiscard]] bool HandleLauncherClick(gfx::Point<std::int32_t> point) {
        g_launcher_open = false;
        const gfx::Rect<std::int32_t> panel = LauncherPanel();
        if (!panel.Contains(point)) return true;
        const std::int32_t relative = point.y - panel.y - LAUNCHER_PADDING;
        if (relative < 0) return true;
        const std::size_t index =
            static_cast<std::size_t>(relative / LAUNCHER_ROW);
        const app::Descriptor* descriptor = app::At(index);
        if (descriptor != nullptr) {
            kernel::proc::Pid pid{};
            core::Text error;
            if (!app::Launch(core::StringView{descriptor->id},
                             core::StringView{}, pid, error)) {
                kernel::sys::Log(error.View().Data(), error.View().Size());
            }
        }
        return true;
    }

    [[nodiscard]] kernel::proc::Pid Self() {
        kernel::proc::Process* process = kernel::proc::Processes().Current();
        return process != nullptr ? process->Id() : kernel::proc::Pid{};
    }

    [[nodiscard]] bool SendTo(Service destination, const kernel::proc::Message& message) {
        const kernel::proc::Pid pid = PidOf(destination);
        if (!pid.IsValid()) {
            return false;
        }
        return kernel::proc::Processes().Send(pid, message);
    }

    [[nodiscard]] kernel::proc::Message MakeMessage(kernel::proc::MessageKind kind) {
        kernel::proc::Message message;
        message.kind = kind;
        message.sender = Self();
        return message;
    }

    void LogLine(core::StringView line) {
        (void)kernel::sys::Log(line.Data(), line.Size());
    }

    // ====================================================================
    // SERVICE D'AFFICHAGE
    // ====================================================================

    void CloseAppWindow(AppWindow& app_window);
    bool ForwardAppEvent(void* context, const ui::Event& event);

    void OnAppWindowClose(void* context, ui::Window& window) {
        (void)window;
        auto* app_window = static_cast<AppWindow*>(context);
        if (app_window == nullptr || !app_window->used) return;
        kernel::proc::Message message;
        message.kind = kernel::proc::MessageKind::AppClose;
        message.sender = Self();
        (void)kernel::proc::Processes().Send(app_window->pid, message);
        CloseAppWindow(*app_window);
    }

    [[nodiscard]] AppWindow* FindAppWindow(kernel::proc::Pid pid) {
        for (AppWindow& app_window : g_app_windows) {
            if (app_window.used && app_window.pid == pid) return &app_window;
        }
        return nullptr;
    }

    [[nodiscard]] bool ForwardAppEvent(void* context, const ui::Event& event) {
        auto* app_window = static_cast<AppWindow*>(context);
        if (app_window == nullptr || !app_window->used || g_desktop == nullptr) {
            return false;
        }
        kernel::proc::Message message;
        message.kind = kernel::proc::MessageKind::Input;
        message.sender = Self();
        if (event.type == ui::EventType::KeyDown || event.type == ui::EventType::KeyUp) {
            message.a = static_cast<std::uint64_t>(InputKind::Key);
            message.b = event.key;
            std::uint64_t flags = event.type == ui::EventType::KeyDown
                                      ? static_cast<std::uint64_t>(INPUT_PRESSED)
                                      : 0;
            if (event.shift) flags |= INPUT_SHIFT;
            if (event.control) flags |= INPUT_CONTROL;
            if (event.alt) flags |= INPUT_ALT;
            message.c = flags;
            message.d = event.codepoint;
        } else {
            const gfx::Rect<std::int32_t> content = app_window->window->ContentBounds();
            std::int32_t local_x = event.position.x - content.x;
            std::int32_t local_y = event.position.y - content.y;
            if (content.width > 0 && content.height > 0) {
                local_x = (local_x * app_window->surface_width) / content.width;
                local_y = (local_y * app_window->surface_height) / content.height;
            }
            if (local_x < 0) local_x = 0;
            if (local_y < 0) local_y = 0;
            if (local_x >= app_window->surface_width)
                local_x = app_window->surface_width - 1;
            if (local_y >= app_window->surface_height)
                local_y = app_window->surface_height - 1;
            message.a = static_cast<std::uint64_t>(InputKind::Mouse);
            message.b = event.buttons;
            const auto packed =
                (static_cast<std::uint32_t>(static_cast<std::uint16_t>(local_x)) << 16) |
                static_cast<std::uint32_t>(static_cast<std::uint16_t>(local_y));
            message.c = packed;
            message.d = static_cast<std::uint64_t>(
                static_cast<std::int64_t>(event.wheel));
        }
        return kernel::proc::Processes().Send(app_window->pid, message);
    }

    void CloseAppWindow(AppWindow& app_window) {
        if (!app_window.used) return;
        if (g_desktop != nullptr && app_window.window != nullptr) {
            g_desktop->CloseWindow(*app_window.window);
        }
        app_window.used = false;
        app_window.window = nullptr;
        app_window.view = nullptr;
        app_window.pid = kernel::proc::Pid{};
        app_window.surface_width = 0;
        app_window.surface_height = 0;
        app_window.draw_sequence = nullptr;
    }

    void RejectAppWindow(kernel::proc::Pid pid) {
        if (!pid.IsValid()) return;
        // Sans cette notification, une application dont la fenetre a ete
        // refusee continuerait a dessiner dans une surface invisible.
        kernel::proc::Message close;
        close.kind = kernel::proc::MessageKind::AppClose;
        close.sender = Self();
        (void)kernel::proc::Processes().Send(pid, close);
    }

    [[nodiscard]] bool OpenAppWindow(const kernel::proc::Message& message) {
        const kernel::proc::Pid pid = message.sender;
        if (!pid.IsValid()) return false;
        if (g_desktop == nullptr) {
            RejectAppWindow(pid);
            return false;
        }
        if (AppWindow* existing = FindAppWindow(pid)) {
            if (existing->window != nullptr && existing->view != nullptr) {
                existing->view->SetSurface(
                    reinterpret_cast<const std::uint32_t*>(message.a),
                    static_cast<std::int32_t>(message.b),
                    static_cast<std::int32_t>(message.c));
                existing->view->SetDrawSequence(
                    reinterpret_cast<const std::uint32_t*>(message.d));
                existing->surface_width = static_cast<std::int32_t>(message.b);
                existing->surface_height = static_cast<std::int32_t>(message.c);
                existing->draw_sequence =
                    reinterpret_cast<const std::uint32_t*>(message.d);
                existing->window->SetTitle(core::StringView{message.text});
                g_desktop->Focus(*existing->window);
            }
            return true;
        }
        AppWindow* free_slot = nullptr;
        std::size_t index = 0;
        for (; index < MAX_APP_WINDOWS; ++index) {
            if (!g_app_windows[index].used) {
                free_slot = &g_app_windows[index];
                break;
            }
        }
        if (free_slot == nullptr) {
            RejectAppWindow(pid);
            return false;
        }

        auto* window = new (static_cast<void*>(g_app_window_storage[index]))
            ui::Window(core::StringView{message.text});
        auto* view = new (static_cast<void*>(g_surface_view_storage[index]))
            ui::SurfaceView();
        view->SetSurface(reinterpret_cast<const std::uint32_t*>(message.a),
                         static_cast<std::int32_t>(message.b),
                         static_cast<std::int32_t>(message.c));
        view->SetDrawSequence(
            reinterpret_cast<const std::uint32_t*>(message.d));
        view->SetEventCallback(&ForwardAppEvent, free_slot);
        ui::Window::Builder(*window, g_desktop->GetTheme())
            .Title(core::StringView{message.text})
            .Content(*view)
            .Close(&OnAppWindowClose, free_slot)
            .Build();

        const std::int32_t offset = static_cast<std::int32_t>(index) * 24;
        std::int32_t width = g_logical_width - 120 - offset;
        if (width > 900) width = 900;
        if (width < 360) width = 360;
        std::int32_t height = g_logical_height - 160 - offset;
        if (height > 560) height = 560;
        if (height < 240) height = 240;
        window->Arrange(gfx::Rect<std::int32_t>{48 + offset, 58 + offset, width, height});
        if (g_desktop->AddWindow(*window) == nullptr) {
            window->~Window();
            view->~SurfaceView();
            RejectAppWindow(pid);
            return false;
        }
        free_slot->used = true;
        free_slot->window = window;
        free_slot->view = view;
        free_slot->pid = pid;
        free_slot->surface_width = static_cast<std::int32_t>(message.b);
        free_slot->surface_height = static_cast<std::int32_t>(message.c);
        free_slot->draw_sequence =
            reinterpret_cast<const std::uint32_t*>(message.d);
        g_desktop->SetLauncherWindow(*window);

        const gfx::Rect<std::int32_t> content = window->ContentBounds();
        kernel::proc::Message resize;
        resize.kind = kernel::proc::MessageKind::AppEvent;
        resize.sender = Self();
        resize.a = static_cast<std::uint64_t>(content.width);
        resize.b = static_cast<std::uint64_t>(content.height);
        (void)kernel::proc::Processes().Send(pid, resize);
        return true;
    }

    bool PruneAppWindows() {
        bool closed = false;
        for (AppWindow& app_window : g_app_windows) {
            if (!app_window.used) continue;
            const kernel::proc::Process* process =
                kernel::proc::Processes().Find(app_window.pid);
            if (process == nullptr ||
                process->State() == kernel::proc::ProcessState::Exited ||
                process->State() == kernel::proc::ProcessState::Failed) {
                app::Release(app_window.pid);
                CloseAppWindow(app_window);
                closed = true;
            }
        }
        return closed;
    }

    void DisplayService(kernel::proc::Process& process, void* argument) {
        (void)argument;
        SetPid(Service::Display, process.Id());

        kernel::gfx::DisplayInfo info;
        const auto display = kernel::sys::Display(info);
        LogLine("[display] service demarre\n");
        if (!display.IsOk() || info.width < 320 || info.height < 240) {
            LogLine("[display] framebuffer indisponible, compositeur arrete\n");
            return;
        }

        // La composition reste en 1920x1080 au maximum. Le noyau agrandit
        // cette image vers la resolution physique (2x en 4K) en conservant le
        // rapport d'aspect. `.bss` est deja a zero : aucune boucle de 8 Mio.
        const gfx::DisplayLayout layout = gfx::LayoutFor(
            gfx::Size<std::int32_t>{static_cast<std::int32_t>(info.width),
                      static_cast<std::int32_t>(info.height)});
        {
            core::BasicText<96> resolution;
            resolution.Append("affichage physique ");
            resolution.AppendUnsigned(info.width);
            resolution.Append('x');
            resolution.AppendUnsigned(info.height);
            resolution.Append(" -> logique ");
            resolution.AppendSigned(layout.logical.width);
            resolution.Append('x');
            resolution.AppendSigned(layout.logical.height);
            resolution.Append('\n');
            LogLine(resolution.View());
        }
        std::uint32_t* pixels = g_composition;

        const std::int32_t surface_width = layout.logical.width;
        const std::int32_t surface_height = layout.logical.height;
        g_logical_width = surface_width;
        g_logical_height = surface_height;
        gfx::Canvas compositor{pixels, surface_width, surface_height, surface_width};

        LogLine("[display] tampon alloue, construction interface\n");
        config::SystemSettings settings;
        (void)config::LoadSettings(settings);
        auto* desktop = new (static_cast<void*>(g_desktop_storage))
            ui::Desktop(ui::Theme::Named(core::StringView{settings.theme}));
        g_desktop = desktop;

        LogLine("[display] bureau construit\n");
        desktop->Initialise(compositor);
        desktop->SetUptime("uptime : demarrage");
        desktop->SetMemory("memoire : -");

        std::uint8_t previous_buttons = 0;
        std::uint64_t last_clock = 0;
        std::uint64_t last_status = 0;
        core::BasicText<16> displayed_clock{};
        constexpr std::uint64_t STATUS_PERIOD_MS = 5000;
        gfx::FramePacer pacer;
        pacer.Configure(settings.vsync ? gfx::VSyncMode::EveryRefresh
                                       : gfx::VSyncMode::Disabled);
        bool failed_present = false;
        bool dirty = true;
        bool full_damage = true;
        bool has_damage = false;
        gfx::Rect<std::int32_t> pending_damage{};

        auto mark_full = [&full_damage]() { full_damage = true; };
        auto mark_damage = [&](gfx::Rect<std::int32_t> rect) {
            if (full_damage || rect.Empty()) {
                return;
            }
            if (!has_damage) {
                pending_damage = rect;
                has_damage = true;
                return;
            }
            const std::int32_t left =
                rect.x < pending_damage.x ? rect.x : pending_damage.x;
            const std::int32_t top =
                rect.y < pending_damage.y ? rect.y : pending_damage.y;
            const std::int32_t right =
                rect.Right() > pending_damage.Right() ? rect.Right()
                                                      : pending_damage.Right();
            const std::int32_t bottom =
                rect.Bottom() > pending_damage.Bottom() ? rect.Bottom()
                                                        : pending_damage.Bottom();
            pending_damage = gfx::Rect<std::int32_t>{left, top, right - left,
                                                     bottom - top};
        };

        LogLine("[display] boucle de composition\n");
        while (!process.StopRequested()) {
            kernel::proc::Message message;
            while (process.Box().TryReceive(message)) {
                if (message.kind == kernel::proc::MessageKind::Input) {
                    // Une entree peut changer un survol, un focus ou deplacer
                    // une fenetre : seule une presentation complete est sure.
                    mark_full();
                    if (message.a == static_cast<std::uint64_t>(InputKind::Key)) {
                        const auto flags = message.c;
                        const bool pressed = (flags & INPUT_PRESSED) != 0;
                        const auto key = static_cast<ui::Key>(message.b);
                        const auto codepoint = static_cast<std::uint32_t>(message.d);
                        const ui::Event event = ui::KeyEvent(
                            key, pressed, codepoint, (flags & INPUT_SHIFT) != 0,
                            (flags & INPUT_CONTROL) != 0, (flags & INPUT_ALT) != 0);
                        dirty = desktop->Handle(event) || dirty;
                    } else if (message.a == static_cast<std::uint64_t>(InputKind::Mouse)) {
                        const auto packed = static_cast<std::uint32_t>(message.c);
                        const std::int16_t x = static_cast<std::int16_t>(packed >> 16);
                        const std::int16_t y = static_cast<std::int16_t>(packed & 0xFFFFu);
                        const auto buttons = static_cast<std::uint8_t>(message.b);
                        const gfx::Point<std::int32_t> point = layout.ToLogical(gfx::Point<std::int32_t>{x, y});

                        const std::uint8_t appeared = static_cast<std::uint8_t>(buttons & ~previous_buttons);
                        const std::uint8_t released = static_cast<std::uint8_t>(previous_buttons & ~buttons);
                        if (appeared != 0) {
                            bool consumed = false;
                            if (g_launcher_open) {
                                consumed = HandleLauncherClick(point);
                            } else if (LauncherButton(point)) {
                                g_launcher_open = true;
                                consumed = true;
                            }
                            if (!consumed) {
                                dirty = desktop->Handle(ui::MouseEvent(
                                            ui::EventType::MouseDown, point,
                                            buttons)) || dirty;
                            }
                            dirty = true;
                        }
                        if (released != 0) {
                            dirty = desktop->Handle(ui::MouseEvent(ui::EventType::MouseUp,
                                                                   point, buttons)) || dirty;
                        }
                        dirty = desktop->Handle(ui::MouseEvent(ui::EventType::MouseMove,
                                                               point, buttons)) || dirty;
                        previous_buttons = buttons;

                        const auto wheel = static_cast<std::int32_t>(message.d);
                        if (wheel != 0) {
                            ui::Event event = ui::MouseEvent(ui::EventType::Wheel, point,
                                                             buttons);
                            event.wheel = wheel;
                            dirty = desktop->Handle(event) || dirty;
                        }
                    }
                } else if (message.kind == kernel::proc::MessageKind::AppOpen) {
                    if (OpenAppWindow(message)) {
                        mark_full();
                        dirty = true;
                    } else {
                        LogLine("[display] fenetre applicative refusee\n");
                    }
                } else if (message.kind == kernel::proc::MessageKind::AppDamage) {
                    AppWindow* app_window = FindAppWindow(message.sender);
                    if (app_window != nullptr && app_window->window != nullptr) {
                        mark_damage(app_window->window->ContentBounds());
                    } else {
                        mark_full();
                    }
                    dirty = true;
                } else if (message.kind == kernel::proc::MessageKind::AppClose) {
                    AppWindow* app_window = FindAppWindow(message.sender);
                    if (app_window != nullptr) {
                        app::Release(message.sender);
                        CloseAppWindow(*app_window);
                        mark_full();
                        dirty = true;
                    }
                } else if (message.kind == kernel::proc::MessageKind::DeviceEvent) {
                    core::BasicText<96> notification;
                    notification.Append("peripheriques : ");
                    notification.AppendUnsigned(message.a);
                    desktop->SetNotification(notification.View());
                    mark_full();
                    dirty = true;
                }
            }

            const std::uint64_t now = static_cast<std::uint64_t>(kernel::sys::UptimeMs().value);
            if (now - last_clock >= 1000) {
                last_clock = now;
                config::SystemSettings latest;
                if (config::LoadSettings(latest)) {
                    if (core::StringView{latest.theme} !=
                        core::StringView{settings.theme}) {
                        settings = latest;
                        desktop->SetTheme(ui::Theme::Named(
                            core::StringView{settings.theme}));
                        pacer.Configure(settings.vsync
                                            ? gfx::VSyncMode::EveryRefresh
                                            : gfx::VSyncMode::Disabled);
                        mark_full();
                        dirty = true;
                    } else {
                        settings = latest;
                    }
                }

                HAL::Rtc::DateTime date;
                if (HAL::Rtc::Read(date)) {
                    std::uint32_t hour = date.hour;
                    if (!settings.utc) {
                        hour = (hour + 1) % 24;
                    }
                    core::BasicText<16> clock;
                    clock.AppendUnsigned(hour);
                    clock.Append(':');
                    if (date.minute < 10) clock.Append('0');
                    clock.AppendUnsigned(date.minute);
                    // Le texte ne change qu'une fois par minute : inutile de
                    // recomposer tout le bureau a chaque seconde.
                    if (!clock.Equals(displayed_clock.View())) {
                        displayed_clock.Assign(clock.View());
                        desktop->SetClock(clock.View());
                        mark_damage(gfx::Rect<std::int32_t>{
                            surface_width - 100, 0, 100,
                            desktop->GetTheme().topbar_height});
                        dirty = true;
                    }
                }

                if (last_status == 0 ||
                    now - last_status >= STATUS_PERIOD_MS) {
                    last_status = now;

                    kernel::sys::MemoryInfo memory;
                    if (kernel::sys::Memory(memory).IsOk()) {
                        core::BasicText<64> text;
                        text.Append("memoire libre : ");
                        text.AppendUnsigned(memory.free_pages * 4096 / (1024 * 1024));
                        text.Append(" Mio");
                        desktop->SetMemory(text.View());
                    }
                    core::BasicText<48> uptime;
                    uptime.Append("uptime : ");
                    uptime.AppendUnsigned(now / 1000);
                    uptime.Append(" s");
                    desktop->SetUptime(uptime.View());

                    std::uint32_t processes = 0;
                    kernel::sys::ProcessRecord record;
                    while (kernel::sys::Invoke(kernel::sys::Number::ProcessList,
                                               kernel::sys::Args::Of(
                                                   processes,
                                                   reinterpret_cast<std::uintptr_t>(&record)))
                               .value != 0) {
                        ++processes;
                    }
                    std::uint32_t devices = 0;
                    kernel::sys::DeviceRecord device;
                    while (kernel::sys::Invoke(kernel::sys::Number::DeviceList,
                                               kernel::sys::Args::Of(
                                                   devices,
                                                   reinterpret_cast<std::uintptr_t>(&device)))
                               .value != 0) {
                        ++devices;
                    }
                    desktop->SetProcessCount(processes);
                    desktop->SetDeviceCount(devices);
                    app::ReapSessions();
                    const bool closed = PruneAppWindows();
                    if (closed) {
                        mark_full();
                    } else {
                        const std::int32_t topbar =
                            desktop->GetTheme().topbar_height;
                        mark_damage(gfx::Rect<std::int32_t>{
                            surface_width - 260, topbar + 10, 250, 200});
                    }
                    dirty = true;
                }
            }

            if (dirty) {
                desktop->Draw();
                DrawLauncher(compositor, desktop->GetTheme());

                // Un chemin qui aurait oublie de marquer sa zone doit rester
                // correct : on retombe alors sur une presentation complete.
                if (!full_damage && !has_damage) {
                    full_damage = true;
                }

                bool presented_ok = false;
                if (full_damage) {
                    const auto presented = kernel::sys::Present(
                        pixels, static_cast<std::uint32_t>(surface_width),
                        static_cast<std::uint32_t>(surface_height),
                        static_cast<std::uint32_t>(surface_width * 4));
                    presented_ok = presented.IsOk();
                } else {
                    std::int32_t left = pending_damage.x;
                    std::int32_t top = pending_damage.y;
                    std::int32_t right = pending_damage.Right();
                    std::int32_t bottom = pending_damage.Bottom();
                    if (left < 0) left = 0;
                    if (top < 0) top = 0;
                    if (right > surface_width) right = surface_width;
                    if (bottom > surface_height) bottom = surface_height;
                    if (left < right && top < bottom) {
                        const kernel::sys::DisplayDamage damage{
                            left, top, right - left, bottom - top};
                        const auto presented = kernel::sys::PresentRegion(
                            pixels, static_cast<std::uint32_t>(surface_width),
                            static_cast<std::uint32_t>(surface_height),
                            static_cast<std::uint32_t>(surface_width * 4),
                            damage);
                        presented_ok = presented.IsOk();
                        if (!presented_ok) {
                            // Une region refusee ne doit pas laisser l'ecran
                            // desynchronise : repasser par l'image complete.
                            const auto fallback = kernel::sys::Present(
                                pixels,
                                static_cast<std::uint32_t>(surface_width),
                                static_cast<std::uint32_t>(surface_height),
                                static_cast<std::uint32_t>(surface_width * 4));
                            presented_ok = fallback.IsOk();
                        }
                    } else {
                        presented_ok = true;
                    }
                }

                if (!presented_ok && !failed_present) {
                    failed_present = true;
                    LogLine("[display] presentation impossible\n");
                }
                full_damage = false;
                has_damage = false;
                pending_damage = gfx::Rect<std::int32_t>{};
                dirty = false;
                pacer.MarkPresented(static_cast<std::uint64_t>(
                    kernel::sys::UptimeMs().value));
            }

            const std::uint64_t before_sleep = static_cast<std::uint64_t>(
                kernel::sys::UptimeMs().value);
            std::uint64_t delay = pacer.DelayMs(before_sleep);
            // Au repos, ne pas reveiller le compositeur a chaque milliseconde :
            // 60 Hz suffisent pour livrer une entree avec une latence percue
            // nulle, sans redessiner une image identique.
            if (!dirty && delay < 16) {
                delay = 16;
            }
            (void)kernel::sys::Sleep(delay == 0 ? 1 : delay);
        }

        LogLine("[display] arret\n");
    }

    // ====================================================================
    // SERVICE DE SHELL
    // ====================================================================

    void ShellService(kernel::proc::Process& process, void* argument) {
        (void)argument;
        SetPid(Service::Shell, process.Id());

        auto* host = new (static_cast<void*>(g_host_storage)) runtime::RuntimeHost();
        auto* session = new (static_cast<void*>(g_session_storage)) shell::Session();
        auto* interpreter = new (static_cast<void*>(g_interpreter_storage))
            shell::lang::Interpreter();
        if (!session->InitialiseWith(host, *interpreter)) {
            LogLine("[shell] initialisation impossible\n");
            return;
        }
        host->SetSession(session);
        session->SetWorkingDirectory("/");
        LogLine("[shell] service demarre\n");

        LogLine("[shell] boucle de commandes\n");
        std::uint64_t sequence = 1;
        while (!process.StopRequested()) {
            kernel::proc::Message message;
            if (!process.Box().TryReceive(message)) {
                // Dormir plutot que tourner en Yield : le service de shell est
                // presque toujours inactif et ne doit pas reveiller le noyau
                // cent fois par seconde.
                (void)kernel::sys::Sleep(16);
                continue;
            }
            if (message.kind != kernel::proc::MessageKind::Command) {
                continue;
            }

            core::Text output;
            (void)session->ExecuteLine(core::StringView{message.text}, output);
            const bool clear = session->ConsumeClear();
            const bool exit = session->ExitRequested();
            if (exit) {
                output.Append("fin de session demandee ; le service reste actif\n");
            }

            std::size_t offset = 0;
            bool first = true;
            do {
                const std::size_t remaining = output.Size() - offset;
                const std::size_t chunk = remaining < 220 ? remaining : 220;
                const bool final = offset + chunk >= output.Size();
                kernel::proc::Message response = MakeShellResponse(
                    sequence++, core::StringView{output.CStr() + offset, chunk}, final,
                    first && clear);
                const kernel::proc::Pid destination =
                    message.sender.IsValid() ? message.sender : PidOf(Service::Display);
                while (!kernel::proc::Processes().Send(destination, response) &&
                       !process.StopRequested()) {
                    (void)kernel::sys::Yield();
                }
                offset += chunk;
                first = false;
                if (chunk == 0 && final) {
                    break;
                }
            } while (offset < output.Size());
        }

        LogLine("[shell] arret\n");
    }

    // ====================================================================
    // SERVICE D'ENTREE
    // ====================================================================

    void InputService(kernel::proc::Process& process, void* argument) {
        (void)argument;
        SetPid(Service::Input, process.Id());
        runtime::InputState& state = runtime::SharedInput();
        LogLine("[input] service demarre\n");

        config::SystemSettings settings;
        (void)config::LoadSettings(settings);
        std::uint64_t last_settings = static_cast<std::uint64_t>(
            kernel::sys::UptimeMs().value);

        while (!process.StopRequested()) {
            const std::uint64_t now = static_cast<std::uint64_t>(
                kernel::sys::UptimeMs().value);
            if (now - last_settings >= 1000) {
                last_settings = now;
                config::SystemSettings latest;
                if (config::LoadSettings(latest)) settings = latest;
            }
            kernel::input::Event event;
            const auto polled = kernel::sys::PollInput(event);
            if (!polled.IsOk() || polled.value == 0) {
                (void)kernel::sys::Sleep(4);
                continue;
            }

            kernel::proc::Message message;
            if (event.type == kernel::input::EventType::Key) {
                std::uint16_t key = static_cast<std::uint16_t>(event.code);
                if (core::StringView{settings.keyboard} ==
                    core::StringView{"azerty"}) {
                    switch (key) {
                    case 'q': key = 'a'; break;
                    case 'Q': key = 'A'; break;
                    case 'a': key = 'q'; break;
                    case 'A': key = 'Q'; break;
                    case 'w': key = 'z'; break;
                    case 'W': key = 'Z'; break;
                    case 'z': key = 'w'; break;
                    case 'Z': key = 'W'; break;
                    case ';': key = 'm'; break;
                    case ':': key = 'M'; break;
                    default: break;
                    }
                }
                state.last_key = key;
                message = MakeKeyMessage(key, key, event.pressed,
                                         event.modifiers.shift, event.modifiers.control,
                                         event.modifiers.alt);
            } else if (event.type == kernel::input::EventType::Mouse) {
                state.x = event.x;
                state.y = event.y;
                state.buttons = event.buttons;
                state.valid = true;
                message = MakeMouseMessage(event.x, event.y, event.buttons, event.wheel);
            } else {
                continue;
            }

            (void)SendTo(Service::Display, message);
        }

        LogLine("[input] arret\n");
    }

    // ====================================================================
    // SERVICE DE PERIPHERIQUES
    // ====================================================================

    void DeviceService(kernel::proc::Process& process, void* argument) {
        (void)argument;
        SetPid(Service::Device, process.Id());
        LogLine("[device] service demarre\n");

        std::uint32_t previous = 0;
        while (!process.StopRequested()) {
            std::uint32_t count = 0;
            kernel::sys::DeviceRecord record;
            while (kernel::sys::Invoke(kernel::sys::Number::DeviceList,
                                       kernel::sys::Args::Of(
                                           count,
                                           reinterpret_cast<std::uintptr_t>(&record)))
                       .value != 0) {
                ++count;
            }

            if (count != previous) {
                previous = count;
                kernel::proc::Message message =
                    MakeMessage(kernel::proc::MessageKind::DeviceEvent);
                message.a = count;
                (void)SendTo(Service::Display, message);

                core::BasicText<64> line;
                line.Append("[device] peripheriques detectes : ");
                line.AppendUnsigned(count);
                line.Append('\n');
                (void)kernel::sys::Log(line.CStr(), line.Size());
            }

            (void)kernel::sys::Sleep(2000);
        }

        LogLine("[device] arret\n");
    }

} /* namespace */

// ============================================================================
// REGISTRE ET DEMARRAGE
// ============================================================================

Registry& Services() {
    return g_registry;
}

kernel::proc::Pid PidOf(Service service) {
    switch (service) {
    case Service::Display: return g_registry.display;
    case Service::Shell: return g_registry.shell;
    case Service::Input: return g_registry.input;
    case Service::Device: return g_registry.device;
    case Service::None: break;
    }
    return kernel::proc::Pid{};
}

void SetPid(Service service, kernel::proc::Pid pid) {
    switch (service) {
    case Service::Display: g_registry.display = pid; break;
    case Service::Shell: g_registry.shell = pid; break;
    case Service::Input: g_registry.input = pid; break;
    case Service::Device: g_registry.device = pid; break;
    case Service::None: break;
    }
}

const char* NameOf(Service service) {
    switch (service) {
    case Service::Display: return "display";
    case Service::Shell: return "shell";
    case Service::Input: return "input";
    case Service::Device: return "device";
    case Service::None: return "none";
    }
    return "?";
}

kernel::proc::Message MakeKeyMessage(std::uint16_t key, std::uint32_t codepoint,
                                     bool pressed, bool shift, bool control,
                                     bool alt) {
    kernel::proc::Message message;
    message.kind = kernel::proc::MessageKind::Input;
    message.a = static_cast<std::uint64_t>(InputKind::Key);
    message.b = key;
    std::uint64_t flags = pressed ? static_cast<std::uint64_t>(INPUT_PRESSED) : 0;
    if (shift) flags |= INPUT_SHIFT;
    if (control) flags |= INPUT_CONTROL;
    if (alt) flags |= INPUT_ALT;
    message.c = flags;
    message.d = codepoint;
    return message;
}

kernel::proc::Message MakeMouseMessage(std::int16_t x, std::int16_t y,
                                       std::uint8_t buttons, std::int8_t wheel) {
    kernel::proc::Message message;
    message.kind = kernel::proc::MessageKind::Input;
    message.a = static_cast<std::uint64_t>(InputKind::Mouse);
    message.b = buttons;
    const auto packed = (static_cast<std::uint32_t>(static_cast<std::uint16_t>(x)) << 16) |
                        static_cast<std::uint32_t>(static_cast<std::uint16_t>(y));
    message.c = packed;
    message.d = static_cast<std::uint64_t>(static_cast<std::int64_t>(wheel));
    return message;
}

kernel::proc::Message MakeShellResponse(std::uint64_t sequence,
                                        core::StringView text, bool final,
                                        bool clear) {
    kernel::proc::Message message;
    message.kind = kernel::proc::MessageKind::Response;
    message.a = sequence;
    message.b = (final ? static_cast<std::uint64_t>(SHELL_FINAL) : 0) |
                (clear ? static_cast<std::uint64_t>(SHELL_CLEAR) : 0);
    // Copie exactement le morceau demande : `SetText` s'arreterait au premier
    // zero et ne connait pas la longueur d'un fragment issu d'un tampon.
    std::size_t length = text.Size();
    if (length >= kernel::proc::MESSAGE_TEXT) {
        length = kernel::proc::MESSAGE_TEXT - 1;
    }
    for (std::size_t index = 0; index < length; ++index) {
        message.text[index] = text[index];
    }
    message.text[length] = '\0';
    return message;
}

kernel::proc::Message MakeCommandMessage(core::StringView line) {
    kernel::proc::Message message;
    message.kind = kernel::proc::MessageKind::Command;
    std::size_t length = line.Size();
    if (length >= kernel::proc::MESSAGE_TEXT) {
        length = kernel::proc::MESSAGE_TEXT - 1;
    }
    for (std::size_t index = 0; index < length; ++index) {
        message.text[index] = line[index];
    }
    message.text[length] = '\0';
    return message;
}

bool LaunchBackend(Service service, kernel::proc::Pid& pid) {
    const kernel::proc::Pid existing = PidOf(service);
    const kernel::proc::Process* running =
        existing.IsValid() ? kernel::proc::Processes().Find(existing) : nullptr;
    if (running != nullptr &&
        (running->State() == kernel::proc::ProcessState::Starting ||
         running->State() == kernel::proc::ProcessState::Running)) {
        pid = existing;
        return true;
    }

    kernel::proc::Process* process = nullptr;
    switch (service) {
    case Service::Display:
        process = kernel::proc::Processes().Start("display", &DisplayService, nullptr,
                                                  kernel::sched::PRIORITY_NORMAL);
        break;
    case Service::Shell:
        process = kernel::proc::Processes().Start("shell", &ShellService, nullptr,
                                                  kernel::sched::PRIORITY_NORMAL);
        break;
    case Service::Input:
        process = kernel::proc::Processes().Start("input", &InputService, nullptr,
                                                  kernel::sched::PRIORITY_NORMAL);
        break;
    case Service::Device:
        process = kernel::proc::Processes().Start("device", &DeviceService, nullptr,
                                                  kernel::sched::PRIORITY_NORMAL);
        break;
    case Service::None:
        return false;
    }
    if (process == nullptr) {
        return false;
    }
    SetPid(service, process->Id());
    pid = process->Id();
    return true;
}

void StopAllBackends() {
    const Service services[] = {Service::Display, Service::Shell, Service::Input,
                                Service::Device};
    for (const Service service : services) {
        const kernel::proc::Pid pid = PidOf(service);
        kernel::proc::Process* process = kernel::proc::Processes().Find(pid);
        if (process != nullptr) {
            process->RequestStop();
        }
    }
}

bool StartAll() {
    if (g_started) {
        return true;
    }
    g_started = true;

    kernel::proc::Process* display = kernel::proc::Processes().Start(
        "display", &DisplayService, nullptr, kernel::sched::PRIORITY_NORMAL);
    if (display == nullptr) {
        return false;
    }
    SetPid(Service::Display, display->Id());

    kernel::proc::Process* shell = kernel::proc::Processes().Start(
        "shell", &ShellService, nullptr, kernel::sched::PRIORITY_NORMAL);
    if (shell == nullptr) {
        return false;
    }
    SetPid(Service::Shell, shell->Id());

    kernel::proc::Process* input = kernel::proc::Processes().Start(
        "input", &InputService, nullptr, kernel::sched::PRIORITY_NORMAL);
    if (input == nullptr) {
        return false;
    }
    SetPid(Service::Input, input->Id());

    kernel::proc::Process* device = kernel::proc::Processes().Start(
        "device", &DeviceService, nullptr, kernel::sched::PRIORITY_NORMAL);
    if (device == nullptr) {
        return false;
    }
    SetPid(Service::Device, device->Id());

    return true;
}

} /* namespace aura::service */
