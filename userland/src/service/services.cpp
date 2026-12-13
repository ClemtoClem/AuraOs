#include "service/protocol.hpp"
#include "service/services.hpp"
#include "service/display_config.hpp"

#include "app/application.hpp"
#include "config/settings.hpp"
#include "config/storage.hpp"
#include "config/timezone.hpp"
#include "core/i18n.hpp"
#include "gfx/display_layout.hpp"
#include "gfx/font_system.hpp"
#include "gfx/frame.hpp"
#include "hal/rtc.hpp"
#include "input/manager.hpp"
#include "proc/process.hpp"
#include "runtime/host.hpp"
#include "runtime/input_state.hpp"
#include "sched/runtime.hpp"
#include "shell/session.hpp"
#include "sys/abi.hpp"
#include "security/accounts.hpp"
#include "security/sha512.hpp"
#include "ui/desktop.hpp"
#include "ui/greeter.hpp"
#include "ui/widgets.hpp"

namespace aura::service {

namespace {

    namespace display = service::display;

    constinit Registry g_registry{};
    constinit bool g_started = false;

    constexpr std::int32_t MAX_LOGICAL_WIDTH = 1920;
    constexpr std::int32_t MAX_LOGICAL_HEIGHT = 1080;
    constexpr std::size_t SCREEN_PIXELS =
        static_cast<std::size_t>(MAX_LOGICAL_WIDTH) * MAX_LOGICAL_HEIGHT;

    /// Tampons statiques : il n'y a qu'un ecran, et les reserver en .bss evite
    /// de dependre du chemin des grandes allocations a chaque demarrage du
    /// compositeur. Le fichier binaire n'en grossit pas.
    alignas(16) std::uint32_t g_composition[SCREEN_PIXELS]{};
    /// Fond d'ecran calcule une fois, puis recopie par lignes.
    alignas(16) std::uint32_t g_wallpaper[SCREEN_PIXELS]{};

    constexpr std::size_t MAX_APP_WINDOWS = app::MAX_SESSIONS;
    static_assert(MAX_APP_WINDOWS <= ui::Desktop::MAX_WINDOWS,
                  "Le bureau doit pouvoir accueillir toutes les sessions applicatives.");

    struct AppWindow {
        bool used = false;
        ui::Window* window = nullptr;
        ui::SurfaceView* view = nullptr;
        aura::kernel::proc::Pid pid{};
        std::int32_t surface_width = 0;
        std::int32_t surface_height = 0;
    };

    alignas(ui::Window) std::uint8_t g_app_window_storage[MAX_APP_WINDOWS][sizeof(ui::Window)]{};
    alignas(ui::SurfaceView) std::uint8_t g_surface_view_storage[MAX_APP_WINDOWS][
        sizeof(ui::SurfaceView)]{};
    alignas(ui::Desktop) std::uint8_t g_desktop_storage[sizeof(ui::Desktop)]{};
    alignas(runtime::RuntimeHost) std::uint8_t g_host_storage[sizeof(runtime::RuntimeHost)]{};
    alignas(shell::Session) std::uint8_t g_session_storage[sizeof(shell::Session)]{};
    alignas(shell::lang::Interpreter) std::uint8_t g_interpreter_storage[
        sizeof(shell::lang::Interpreter)]{};
    AppWindow g_app_windows[MAX_APP_WINDOWS]{};
    ui::Desktop* g_desktop = nullptr;
    /// Ecrans d'accueil (demarrage, premier demarrage, connexion) : leur
    /// arene de widgets vit en .bss, comme le bureau.
    alignas(ui::Greeter) std::uint8_t g_greeter_storage[sizeof(ui::Greeter)]{};
    ui::Greeter* g_greeter = nullptr;
    ui::LauncherEntry g_launchers[ui::Desktop::MAX_LAUNCHERS]{};

    [[nodiscard]] aura::kernel::proc::Pid Self() {
        aura::kernel::proc::Process* process = aura::kernel::proc::Processes().Current();
        return process != nullptr ? process->Id() : aura::kernel::proc::Pid{};
    }

    [[nodiscard]] bool SendTo(Service destination, const aura::kernel::proc::Message& message) {
        const aura::kernel::proc::Pid pid = PidOf(destination);
        return pid.IsValid() && aura::kernel::proc::Processes().Send(pid, message);
    }

    void LogLine(aura::kernel::lib::StringView line) {
        (void)aura::kernel::sys::Log(line.Data(), line.Size());
    }

    [[nodiscard]] std::uint64_t Now() {
        return static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value);
    }

    [[nodiscard]] ui::DesktopMode ModeOf(const config::SystemSettings& settings) {
        const aura::kernel::lib::StringView mode{settings.mode};
        if (mode == aura::kernel::lib::StringView{"desktop"}) return ui::DesktopMode::Desktop;
        if (mode == aura::kernel::lib::StringView{"tablet"}) return ui::DesktopMode::Tablet;
        return ui::DesktopMode::Auto;
    }

    // ====================================================================
    // FENETRES APPLICATIVES
    // ====================================================================

    void CloseAppWindow(AppWindow& app_window);

    [[nodiscard]] AppWindow* FindAppWindow(aura::kernel::proc::Pid pid) {
        for (AppWindow& app_window : g_app_windows) {
            if (app_window.used && app_window.pid == pid) return &app_window;
        }
        return nullptr;
    }

    [[nodiscard]] AppWindow* FindAppWindow(const ui::Window& window) {
        for (AppWindow& app_window : g_app_windows) {
            if (app_window.used && app_window.window == &window) return &app_window;
        }
        return nullptr;
    }

    /// Annonce a l'application la taille de sa zone cliente.
    void SendResize(const AppWindow& app_window) {
        if (app_window.window == nullptr) return;
        const gfx::Rect<std::int32_t> content = app_window.window->ContentBounds();
        aura::kernel::proc::Message resize;
        resize.kind = aura::kernel::proc::MessageKind::AppEvent;
        resize.sender = Self();
        resize.a = static_cast<std::uint64_t>(content.width > 0 ? content.width : 1);
        resize.b = static_cast<std::uint64_t>(content.height > 0 ? content.height : 1);
        (void)aura::kernel::proc::Processes().Send(app_window.pid, resize);
    }

    void OnAppWindowClose(void* context, ui::Window& window) {
        (void)window;
        auto* app_window = static_cast<AppWindow*>(context);
        if (app_window == nullptr || !app_window->used) return;
        aura::kernel::proc::Message message;
        message.kind = aura::kernel::proc::MessageKind::AppClose;
        message.sender = Self();
        (void)aura::kernel::proc::Processes().Send(app_window->pid, message);
        CloseAppWindow(*app_window);
    }

    /// Relaie un evenement de la fenetre a son application, en coordonnees
    /// de surface : la surface peut etre plus petite que la zone cliente
    /// pendant un redimensionnement, ou si la memoire graphique a manque.
    [[nodiscard]] bool ForwardAppEvent(void* context, const ui::Event& event) {
        auto* app_window = static_cast<AppWindow*>(context);
        if (app_window == nullptr || !app_window->used || app_window->window == nullptr) {
            return false;
        }
        ui::Event local = event;
        if (event.type == ui::EventType::MouseMove || event.type == ui::EventType::MouseDown ||
            event.type == ui::EventType::MouseUp || event.type == ui::EventType::Wheel) {
            const gfx::Rect<std::int32_t> content = app_window->window->ContentBounds();
            std::int32_t x = event.position.x - content.x;
            std::int32_t y = event.position.y - content.y;
            if (content.width > 0 && content.height > 0) {
                x = (x * app_window->surface_width) / content.width;
                y = (y * app_window->surface_height) / content.height;
            }
            if (x < 0) x = 0;
            if (y < 0) y = 0;
            if (x >= app_window->surface_width) x = app_window->surface_width - 1;
            if (y >= app_window->surface_height) y = app_window->surface_height - 1;
            local.position = gfx::Point<std::int32_t>{x, y};
        }
        aura::kernel::proc::Message message = MakeInputMessage(local);
        message.sender = Self();

        // Une application occupee (reconstruction, redimensionnement) ne doit
        // pas perdre un clic sous un flot de deplacements : les deplacements
        // sont abandonnes quand sa boite est a moitie pleine, les clics et les
        // touches sont reessayes brievement. Le relais ne demande pas de
        // redessin : l'application signale elle-meme ses zones par AppDamage.
        aura::kernel::proc::Process* target = aura::kernel::proc::Processes().Find(app_window->pid);
        if (target == nullptr) return false;
        if (event.type == ui::EventType::MouseMove) {
            if (target->Box().Count() < aura::kernel::proc::MAILBOX_CAPACITY / 2) {
                (void)aura::kernel::proc::Processes().Send(app_window->pid, message);
            }
            return false;
        }
        for (int attempt = 0; attempt < 32; ++attempt) {
            if (aura::kernel::proc::Processes().Send(app_window->pid, message)) break;
            (void)aura::kernel::sys::Yield();
        }
        return false;
    }

    void CloseAppWindow(AppWindow& app_window) {
        if (!app_window.used) return;
        if (g_desktop != nullptr && app_window.window != nullptr) {
            g_desktop->CloseWindow(*app_window.window);
        }
        if (app_window.window != nullptr) app_window.window->~Window();
        if (app_window.view != nullptr) app_window.view->~SurfaceView();
        app_window = AppWindow{};
    }

    void RejectAppWindow(aura::kernel::proc::Pid pid) {
        if (!pid.IsValid()) return;
        // Sans cette notification, une application dont la fenetre a ete
        // refusee continuerait a dessiner dans une surface invisible.
        aura::kernel::proc::Message close;
        close.kind = aura::kernel::proc::MessageKind::AppClose;
        close.sender = Self();
        (void)aura::kernel::proc::Processes().Send(pid, close);
    }

    void UpdateSurface(AppWindow& app_window, const aura::kernel::proc::Message& message) {
        app_window.surface_width = static_cast<std::int32_t>(message.b);
        app_window.surface_height = static_cast<std::int32_t>(message.c);
        app_window.view->SetSurface(reinterpret_cast<const std::uint32_t*>(message.a),
                                    app_window.surface_width, app_window.surface_height);
        app_window.view->SetDrawSequence(reinterpret_cast<const std::uint32_t*>(message.d));
    }

    [[nodiscard]] bool OpenAppWindow(const aura::kernel::proc::Message& message) {
        const aura::kernel::proc::Pid pid = message.sender;
        if (!pid.IsValid()) return false;
        if (g_desktop == nullptr) {
            RejectAppWindow(pid);
            return false;
        }
        if (AppWindow* existing = FindAppWindow(pid)) {
            // Nouvelle surface apres un redimensionnement : pas de changement
            // de focus ni de pile, seulement le contenu.
            UpdateSurface(*existing, message);
            existing->window->SetTitle(aura::kernel::lib::StringView{message.text});
            g_desktop->Invalidate(existing->window->FrameBounds());
            return true;
        }
        std::size_t index = 0;
        while (index < MAX_APP_WINDOWS && g_app_windows[index].used) ++index;
        if (index == MAX_APP_WINDOWS) {
            RejectAppWindow(pid);
            return false;
        }
        AppWindow& slot = g_app_windows[index];
        auto* window = new (static_cast<void*>(g_app_window_storage[index]))
            ui::Window(aura::kernel::lib::StringView{message.text});
        auto* view = new (static_cast<void*>(g_surface_view_storage[index])) ui::SurfaceView();
        slot.window = window;
        slot.view = view;
        slot.pid = pid;
        UpdateSurface(slot, message);
        view->SetEventCallback(&ForwardAppEvent, &slot);
        const app::Descriptor* descriptor = app::DescriptorOf(pid);
        ui::Window::Builder(*window, g_desktop->GetTheme())
            .Title(aura::kernel::lib::StringView{message.text})
            .AppId(descriptor != nullptr ? aura::kernel::lib::StringView{descriptor->id} : aura::kernel::lib::StringView{})
            .Content(*view)
            .Close(&OnAppWindowClose, &slot)
            .Build();

        // Fenetres en cascade, a la taille d'une fenetre de bureau confortable.
        const gfx::Rect<std::int32_t> area = g_desktop->WorkArea();
        const auto offset = static_cast<std::int32_t>(index % 6) * 28;
        std::int32_t width = (area.width * 3) / 5;
        std::int32_t height = (area.height * 7) / 10;
        if (width > 960) width = 960;
        if (height > 620) height = 620;
        if (width < ui::Window::MIN_WIDTH) width = ui::Window::MIN_WIDTH;
        if (height < ui::Window::MIN_HEIGHT) height = ui::Window::MIN_HEIGHT;
        std::int32_t x = (area.width - width) / 2 - 84 + offset;
        std::int32_t y = (area.height - height) / 2 - 56 + offset;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        window->Arrange(gfx::Rect<std::int32_t>{x, y, width, height});
        slot.used = true;
        if (g_desktop->AddWindow(*window) == nullptr) {
            CloseAppWindow(slot);
            RejectAppWindow(pid);
            return false;
        }
        SendResize(slot);
        return true;
    }

    bool PruneAppWindows() {
        bool closed = false;
        for (AppWindow& app_window : g_app_windows) {
            if (!app_window.used) continue;
            const aura::kernel::proc::Process* process = aura::kernel::proc::Processes().Find(app_window.pid);
            if (process == nullptr || process->State() == aura::kernel::proc::ProcessState::Exited ||
                process->State() == aura::kernel::proc::ProcessState::Failed) {
                app::Release(app_window.pid);
                CloseAppWindow(app_window);
                closed = true;
            }
        }
        return closed;
    }

    // --- Rappels du bureau ---

    void DesktopLaunch(void* context, aura::kernel::lib::StringView id) {
        (void)context;
        aura::kernel::proc::Pid pid{};
        aura::kernel::lib::Text error;
        if (!app::Launch(id, aura::kernel::lib::StringView{}, pid, error)) {
            LogLine(error.View());
            LogLine("\n");
            if (g_desktop != nullptr) g_desktop->SetNotification(error.View());
        }
    }

    void DesktopPower(void* context, ui::PowerAction action) {
        (void)context;
        (void)aura::kernel::sys::Invoke(action == ui::PowerAction::Shutdown
                                      ? aura::kernel::sys::Number::Shutdown
                                      : aura::kernel::sys::Number::Restart,
                                  aura::kernel::sys::Args{});
    }

    void DesktopResized(void* context, ui::Window& window) {
        (void)context;
        if (AppWindow* app_window = FindAppWindow(window)) SendResize(*app_window);
    }

    /// Super+L ou bouton du menu : la session reste ouverte, ses fenetres
    /// sont masquees (le voile ne montre que le fond d'ecran).
    void DesktopLock(void* context) {
        (void)context;
        if (g_desktop == nullptr || g_greeter == nullptr || !security::HasSession()) return;
        g_greeter->ShowLock();
        g_desktop->SetOverlay(g_greeter);
        LogLine("[session] verrouillee\n");
    }

    void GreeterSessionOpened(void* context) {
        (void)context;
        if (g_desktop == nullptr) return;
        g_desktop->SetOverlay(nullptr);
        security::AccountInfo user;
        if (security::CurrentUser(user)) {
            aura::kernel::lib::BasicText<96> welcome;
            welcome.Append(i18n::L("Bienvenue, ", "Welcome, "));
            welcome.Append(aura::kernel::lib::StringView{user.display});
            g_desktop->SetNotification(welcome.View());
            aura::kernel::lib::BasicText<96> line;
            line.Append("[session] ouverte : ");
            line.Append(aura::kernel::lib::StringView{user.name});
            line.Append(" (");
            line.Append(security::RoleId(user.role));
            line.Append(")\n");
            LogLine(line.View());
        }
    }

    /// Changement d'utilisateur : la session courante est fermee avec ses
    /// applications, comme une deconnexion.
    void GreeterSwitchUser(void* context) {
        (void)context;
        for (AppWindow& app_window : g_app_windows) {
            if (!app_window.used) continue;
            aura::kernel::proc::Message message;
            message.kind = aura::kernel::proc::MessageKind::AppClose;
            message.sender = Self();
            (void)aura::kernel::proc::Processes().Send(app_window.pid, message);
            CloseAppWindow(app_window);
        }
        security::CloseSession();
        LogLine("[session] fermee (changement d'utilisateur)\n");
    }

    void RegisterLaunchers(ui::Desktop& desktop) {
        std::size_t count = 0;
        for (std::size_t index = 0; index < app::Count() && count < ui::Desktop::MAX_LAUNCHERS;
             ++index) {
            const app::Descriptor* descriptor = app::At(index);
            if (descriptor == nullptr) continue;
            g_launchers[count++] = ui::LauncherEntry{descriptor->id, descriptor->name,
                                                     descriptor->description};
        }
        desktop.SetLaunchers(g_launchers, count);
        ui::DesktopCallbacks callbacks;
        callbacks.launch = &DesktopLaunch;
        callbacks.power = &DesktopPower;
        callbacks.resized = &DesktopResized;
        callbacks.lock = &DesktopLock;
        desktop.SetCallbacks(callbacks);
    }

    // --- Zone de notification ---

    void Append2(aura::kernel::lib::BasicText<16>& text, std::uint32_t value) {
        if (value < 10) text.Append('0');
        text.AppendUnsigned(value);
    }

    /// 0 = dimanche (methode de Sakamoto, calendrier gregorien).
    [[nodiscard]] std::uint32_t WeekDay(std::uint32_t year, std::uint32_t month, std::uint32_t day) {
        constexpr std::uint32_t SHIFT[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
        if (month < 3) year -= 1;
        return (year + year / 4 - year / 100 + year / 400 + SHIFT[(month - 1) % 12] + day) % 7;
    }

    /// Le RTC donne l'UTC ; le fuseau des parametres donne l'heure locale.
    void RefreshClock(ui::Desktop& desktop, const config::SystemSettings& settings) {
        HAL::Rtc::DateTime date;
        if (!HAL::Rtc::Read(date)) return;
        std::int32_t offset = 0;
        if (!config::timezone::OffsetOf(aura::kernel::lib::StringView{settings.timezone}, offset)) offset = 0;
        const config::timezone::LocalTime local = config::timezone::ToLocal(
            config::timezone::LocalTime{date.year, date.month, date.day, date.hour, date.minute},
            offset);
        aura::kernel::lib::BasicText<16> time;
        Append2(time, local.hour);
        time.Append(':');
        Append2(time, local.minute);
        aura::kernel::lib::BasicText<16> day;
        Append2(day, local.day);
        day.Append('/');
        Append2(day, local.month);
        day.Append('/');
        day.AppendUnsigned(local.year);
        desktop.SetClock(time.View(), day.View());

        if (g_greeter != nullptr) {
            constexpr const char* DAYS_FR[] = {"Dimanche", "Lundi", "Mardi", "Mercredi",
                                               "Jeudi", "Vendredi", "Samedi"};
            constexpr const char* DAYS_EN[] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                                               "Thursday", "Friday", "Saturday"};
            constexpr const char* MONTHS_FR[] = {"janvier", "fevrier", "mars", "avril",
                                                 "mai", "juin", "juillet", "aout",
                                                 "septembre", "octobre", "novembre", "decembre"};
            constexpr const char* MONTHS_EN[] = {"January", "February", "March", "April",
                                                 "May", "June", "July", "August",
                                                 "September", "October", "November", "December"};
            const bool english = aura::kernel::lib::StringView{settings.language} == aura::kernel::lib::StringView{"en"};
            const std::uint32_t weekday = WeekDay(local.year, local.month, local.day);
            const std::uint32_t month = (local.month - 1) % 12;
            aura::kernel::lib::BasicText<40> long_date;
            long_date.Append(english ? DAYS_EN[weekday] : DAYS_FR[weekday]);
            long_date.Append(english ? ", " : " ");
            if (english) {
                long_date.Append(MONTHS_EN[month]);
                long_date.Append(' ');
                long_date.AppendUnsigned(local.day);
            } else {
                long_date.AppendUnsigned(local.day);
                long_date.Append(' ');
                long_date.Append(MONTHS_FR[month]);
            }
            g_greeter->SetClock(time.View(), long_date.View());
        }
    }

    template <typename Record>
    [[nodiscard]] std::uint32_t CountRecords(aura::kernel::sys::Number number) {
        std::uint32_t count = 0;
        Record record;
        while (aura::kernel::sys::Invoke(number, aura::kernel::sys::Args::Of(
                                               count, reinterpret_cast<std::uintptr_t>(&record)))
                   .value != 0) {
            ++count;
        }
        return count;
    }

    void RefreshStatus(ui::Desktop& desktop) {
        aura::kernel::sys::MemoryInfo memory;
        if (aura::kernel::sys::Memory(memory).IsOk()) {
            desktop.SetMemory(memory.free_pages * 4096 / (1024 * 1024),
                              memory.total_pages * 4096 / (1024 * 1024));
        }
        desktop.SetProcessCount(CountRecords<aura::kernel::sys::ProcessRecord>(
            aura::kernel::sys::Number::ProcessList));
        desktop.SetDeviceCount(CountRecords<aura::kernel::sys::DeviceRecord>(
            aura::kernel::sys::Number::DeviceList));
    }

    // ====================================================================
    // SERVICE D'AFFICHAGE
    // ====================================================================

    /// Presente les zones recomposees. Une region refusee ne doit pas laisser
    /// l'ecran desynchronise : on repasse alors par l'image complete.
    [[nodiscard]] bool Present(const gfx::Canvas& canvas, const gfx::Damage& damage) {
        const auto width = static_cast<std::uint32_t>(canvas.Width());
        const auto height = static_cast<std::uint32_t>(canvas.Height());
        const auto stride = static_cast<std::uint32_t>(canvas.Width() * 4);
        if (!damage.Full()) {
            bool all = true;
            for (std::size_t index = 0; index < damage.Count() && all; ++index) {
                const gfx::Rect<std::int32_t> rect = damage.At(index);
                const aura::kernel::sys::DisplayDamage region{rect.x, rect.y, rect.width, rect.height};
                all = aura::kernel::sys::PresentRegion(canvas.Pixels(), width, height, stride, region)
                          .IsOk();
            }
            if (all) return true;
        }
        return aura::kernel::sys::Present(canvas.Pixels(), width, height, stride).IsOk();
    }

    void LogResolution(std::uint32_t physical_width, std::uint32_t physical_height,
                       const gfx::DisplayLayout& layout) {
        aura::kernel::lib::BasicText<96> line;
        line.Append("affichage physique ");
        line.AppendUnsigned(physical_width);
        line.Append('x');
        line.AppendUnsigned(physical_height);
        line.Append(" -> logique ");
        line.AppendSigned(layout.logical.width);
        line.Append('x');
        line.AppendSigned(layout.logical.height);
        line.Append('\n');
        LogLine(line.View());
    }

    // --- Polices ---

    /// Applique une police des parametres. Un echec (fichier absent, format
    /// non gere) garde la police courante : l'interface reste lisible.
    void ApplyFont(gfx::FontRole role, const char* spec, std::int32_t size) {
        const gfx::FontError error =
            gfx::SetSystemFont(role, aura::kernel::lib::StringView{spec}, size);
        if (error == gfx::FontError::None) return;
        aura::kernel::lib::BasicText<192> line;
        line.Append("police ");
        line.Append(spec);
        line.Append(" ignoree : ");
        line.Append(gfx::Describe(error));
        line.Append('\n');
        LogLine(line.View());
    }

    void ApplyFonts(const config::SystemSettings& settings) {
        ApplyFont(gfx::FontRole::Interface, settings.font, settings.font_size);
        ApplyFont(gfx::FontRole::Monospace, settings.font_mono, settings.font_size);
    }

    [[nodiscard]] bool FontSettingsChanged(const config::SystemSettings& a,
                                           const config::SystemSettings& b) {
        return aura::kernel::lib::StringView{a.font} != aura::kernel::lib::StringView{b.font} ||
               aura::kernel::lib::StringView{a.font_mono} !=
                   aura::kernel::lib::StringView{b.font_mono} ||
               a.font_size != b.font_size;
    }

    // --- Sorties d'affichage ---

    /// Lit toutes les sorties du noyau. @returns leur nombre ; `generation`
    /// recoit le compteur de changements (0 si aucun controleur).
    std::size_t ReadOutputs(aura::kernel::gfx::OutputInfo* outputs, std::uint32_t& generation) {
        generation = 0;
        std::size_t count = 0;
        while (count < aura::kernel::gfx::MAX_OUTPUTS) {
            const auto read = aura::kernel::sys::OutputAt(static_cast<std::uint32_t>(count), outputs[count]);
            if (!read.IsOk() || read.value == 0) break;
            generation = static_cast<std::uint32_t>(read.value);
            ++count;
        }
        return count;
    }

    [[nodiscard]] std::uint32_t OutputGeneration() {
        aura::kernel::gfx::OutputInfo probe;
        const auto read = aura::kernel::sys::OutputAt(0, probe);
        return read.IsOk() ? static_cast<std::uint32_t>(read.value) : 0u;
    }

    void LogPlan(const display::Plan& plan, const aura::kernel::gfx::OutputInfo* outputs) {
        aura::kernel::lib::BasicText<160> line;
        line.Append("[display] bureau ");
        line.AppendSigned(plan.canvas_width);
        line.Append('x');
        line.AppendSigned(plan.canvas_height);
        for (std::size_t index = 0; index < plan.configuration.count; ++index) {
            const aura::kernel::gfx::OutputRequest& request = plan.configuration.outputs[index];
            aura::kernel::lib::BasicText<24> mode;
            display::FormatMode(request.mode, mode);
            line.Append(index == 0 ? " : " : ", ");
            line.Append(outputs[request.output].name);
            line.Append(' ');
            line.Append(mode.View());
        }
        line.Append('\n');
        LogLine(line.View());
    }

    /**
     * Applique la configuration d'affichage : sorties, taille du bureau,
     * ecrans. @returns `false` s'il n'y a aucune sortie pilotable (on garde
     * alors le framebuffer du chargeur et sa mise a l'echelle simple).
     */
    bool ApplyDisplay(const config::SystemSettings& settings, gfx::Canvas& compositor,
                      ui::Desktop& desktop, std::uint32_t& applied_generation) {
        aura::kernel::gfx::OutputInfo outputs[aura::kernel::gfx::MAX_OUTPUTS]{};
        std::uint32_t generation = 0;
        const std::size_t count = ReadOutputs(outputs, generation);
        if (count == 0) return false;
        display::Plan plan = display::BuildPlan(outputs, count, settings, SCREEN_PIXELS);
        if (!plan.valid || !aura::kernel::sys::ConfigureOutputs(plan.configuration).IsOk()) {
            // Reglage impossible (mode refuse, surface trop grande) : l'ecran
            // principal seul, a son mode prefere, plutot qu'un ecran noir.
            LogLine("[display] configuration refusee, ecran principal seul\n");
            plan = display::PrimaryOnly(outputs, count, SCREEN_PIXELS);
            if (!plan.valid || !aura::kernel::sys::ConfigureOutputs(plan.configuration).IsOk()) {
                return false;
            }
        }
        // La configuration change elle-meme la generation : on retient celle
        // qui suit, pour ne pas reconfigurer en boucle.
        applied_generation = OutputGeneration();

        gfx::Rect<std::int32_t> monitors[display::MAX_MONITORS]{};
        for (std::size_t index = 0; index < plan.monitor_count; ++index) {
            monitors[index] = plan.monitors[index].bounds;
        }
        compositor.SetSize(plan.canvas_width, plan.canvas_height);
        input::PublishScreenBounds(plan.canvas_width, plan.canvas_height);
        // Un pointeur absolu couvre l'ecran principal : on publie sa rotation.
        std::uint8_t rotation = 0;
        for (std::size_t index = 0; index < plan.configuration.count; ++index) {
            if (plan.configuration.outputs[index].output == plan.monitors[plan.primary].output) {
                rotation = static_cast<std::uint8_t>(plan.configuration.outputs[index].rotation);
            }
        }
        input::PublishScreenRotation(plan.monitor_count == 1 ? rotation : 0);
        desktop.SetMonitors(monitors, plan.monitor_count, plan.primary);
        desktop.Resize(compositor);
        LogPlan(plan, outputs);
        return true;
    }

    [[nodiscard]] bool DisplaySettingsChanged(const config::SystemSettings& a,
                                              const config::SystemSettings& b) {
        const auto differ = [](const char* x, const char* y) {
            return aura::kernel::lib::StringView{x} != aura::kernel::lib::StringView{y};
        };
        return differ(a.display_output, b.display_output) || differ(a.display_mode, b.display_mode) ||
               differ(a.display_scale, b.display_scale) ||
               differ(a.display_rotation, b.display_rotation) ||
               differ(a.display_layout, b.display_layout) ||
               differ(a.display_primary, b.display_primary) ||
               differ(a.display_position, b.display_position);
    }

    // --- Demarrage : etapes reelles, une par image ---

    enum class BootStep : std::uint8_t { Display, Settings, Storage, Accounts, Wallpaper, Services, Count };

    // Noms affiches : `gfx/boot_screen.hpp`, apres l'etape du noyau.
    static_assert(static_cast<std::size_t>(BootStep::Count) ==
                  aura::kernel::gfx::boot::STEP_COUNT - aura::kernel::gfx::boot::FIRST_USER_STEP);

    /// Services dont depend la session : entree (souris, clavier) et shell.
    [[nodiscard]] bool SessionServicesReady() {
        const auto running = [](Service service) {
            const aura::kernel::proc::Process* process = aura::kernel::proc::Processes().Find(PidOf(service));
            return process != nullptr && process->State() == aura::kernel::proc::ProcessState::Running;
        };
        return running(Service::Input) && running(Service::Shell);
    }

    void DisplayService(aura::kernel::proc::Process& process, void* argument) {
        (void)argument;
        SetPid(Service::Display, process.Id());

        aura::kernel::gfx::DisplayInfo info;
        LogLine("[display] service demarre\n");
        if (!aura::kernel::sys::Display(info).IsOk() || info.width < 320 || info.height < 240) {
            LogLine("[display] framebuffer indisponible, compositeur arrete\n");
            return;
        }

        // La composition reste en 1920x1080 au maximum. Le noyau agrandit
        // cette image vers la resolution physique (2x en 4K) en conservant le
        // rapport d'aspect. `.bss` est deja a zero : aucune boucle de 8 Mio.
        gfx::DisplayLayout layout = gfx::LayoutFor(gfx::Size<std::int32_t>{
            static_cast<std::int32_t>(info.width), static_cast<std::int32_t>(info.height)});
        LogResolution(info.width, info.height, layout);
        gfx::Canvas compositor{g_composition, layout.logical.width, layout.logical.height,
                               layout.logical.width};
        input::PublishScreenBounds(layout.logical.width, layout.logical.height);

        config::SystemSettings settings = config::Current();
        std::uint32_t generation = config::Generation();
        ApplyFonts(settings);
        std::uint32_t font_generation = gfx::FontGeneration();
        auto* desktop = new (static_cast<void*>(g_desktop_storage))
            ui::Desktop(ui::Theme::Named(aura::kernel::lib::StringView{settings.theme}));
        g_desktop = desktop;
        desktop->SetMode(ModeOf(settings));
        desktop->Initialise(compositor);
        desktop->SetWallpaperBuffer(g_wallpaper, SCREEN_PIXELS);
        desktop->SetWallpaper(aura::kernel::lib::StringView{settings.wallpaper});
        RegisterLaunchers(*desktop);

        // Ecran de demarrage : il recouvre le bureau jusqu'a l'ouverture
        // d'une session. Chaque etape fait son vrai travail entre deux images.
        auto* greeter = new (static_cast<void*>(g_greeter_storage))
            ui::Greeter(*desktop, ui::Theme::Named(aura::kernel::lib::StringView{settings.theme}));
        g_greeter = greeter;
        ui::GreeterCallbacks greeter_callbacks;
        greeter_callbacks.session_opened = &GreeterSessionOpened;
        greeter_callbacks.power = &DesktopPower;
        greeter_callbacks.switch_user = &GreeterSwitchUser;
        greeter->SetCallbacks(greeter_callbacks);
        const bool english = aura::kernel::lib::StringView{settings.language} == aura::kernel::lib::StringView{"en"};
        greeter->BeginBoot(english);
        greeter->SetBootStep(0);
        desktop->SetOverlay(greeter);
        RefreshClock(*desktop, settings);
        RefreshStatus(*desktop);

        std::uint32_t output_generation = 0;
        bool managed = false;
        bool display_ready = false;
        std::size_t boot_step = 0;
        std::uint64_t step_since = Now();
        LogLine("[display] ecran de demarrage\n");

        gfx::FramePacer pacer;
        pacer.Configure(settings.vsync ? gfx::VSyncMode::EveryRefresh : gfx::VSyncMode::Disabled);
        std::uint32_t physical_width = info.width;
        std::uint32_t physical_height = info.height;
        std::uint64_t last_display_check = 0;
        std::uint64_t last_clock = 0;
        std::uint64_t last_status = Now();
        std::uint8_t previous_buttons = 0;
        bool failed_present = false;

        LogLine("[display] boucle de composition\n");
        while (!process.StopRequested()) {
            const std::uint64_t now = Now();
            desktop->Tick(now);

            // Demarrage : une etape quand la precedente est a l'ecran (la barre
            // a rattrape sa cible), au plus tard apres 600 ms.
            if (boot_step < static_cast<std::size_t>(BootStep::Count) &&
                ((!desktop->NeedsCompose() && now - step_since >= 120) || now - step_since >= 600)) {
                aura::kernel::lib::BasicText<64> detail;
                switch (static_cast<BootStep>(boot_step)) {
                case BootStep::Display:
                    // Avec un controleur de sorties (virtio-gpu, VGA), le bureau
                    // prend la taille et la disposition de la configuration.
                    managed = ApplyDisplay(settings, compositor, *desktop, output_generation);
                    display_ready = true;
                    LogLine(managed ? "[display] sorties pilotees\n"
                                    : "[display] framebuffer du chargeur\n");
                    detail.AppendUnsigned(static_cast<std::uint32_t>(compositor.Width()));
                    detail.Append('x');
                    detail.AppendUnsigned(static_cast<std::uint32_t>(compositor.Height()));
                    detail.Append(managed ? i18n::L(", sorties pilotees", ", managed outputs")
                                          : i18n::L(", framebuffer du chargeur", ", boot framebuffer"));
                    break;
                case BootStep::Settings:
                    settings = config::Current();
                    detail.Append(aura::kernel::lib::StringView{settings.language});
                    detail.Append(", ");
                    detail.Append(aura::kernel::lib::StringView{settings.keyboard});
                    detail.Append(", ");
                    detail.Append(aura::kernel::lib::StringView{settings.timezone});
                    break;
                case BootStep::Storage:
                    switch (config::Storage()) {
                    case config::StorageState::Loaded:
                        detail.Append(i18n::L("Configuration relue depuis le disque",
                                              "Configuration read from disk"));
                        break;
                    case config::StorageState::Fresh:
                        detail.Append(i18n::L("Disque vierge, initialise", "Blank disk, initialised"));
                        break;
                    default:
                        detail.Append(i18n::L("Aucun disque : reglages non conserves",
                                              "No disk: settings are not kept"));
                        break;
                    }
                    break;
                case BootStep::Accounts: {
                    const std::size_t accounts = security::AccountCount();
                    if (accounts == 0) {
                        detail.Append(i18n::L("Premier demarrage", "First start"));
                    } else {
                        detail.AppendUnsigned(accounts);
                        detail.Append(i18n::L(" compte(s)", " account(s)"));
                    }
                    break;
                }
                case BootStep::Wallpaper:
                    desktop->PrepareWallpaper();
                    break;
                case BootStep::Services: {
                    // Attente bornee : la souris et le clavier doivent repondre
                    // des le premier ecran interactif.
                    const std::uint64_t deadline = Now() + 2000;
                    while (!SessionServicesReady() && Now() < deadline) (void)aura::kernel::sys::Sleep(10);
                    detail.Append(SessionServicesReady() ? "input, shell, device"
                                                         : i18n::L("entree indisponible",
                                                                   "input unavailable"));
                    break;
                }
                case BootStep::Count:
                    break;
                }
                ++boot_step;
                step_since = Now();
                if (boot_step < static_cast<std::size_t>(BootStep::Count)) {
                    greeter->SetBootStep(boot_step, detail.View());
                } else {
                    greeter->FinishBoot();
                    LogLine("[display] demarrage termine\n");
                }
            }

            // Sorties : fenetre hote redimensionnee, ecran branche ou retire.
            if (managed && now - last_display_check >= 250) {
                last_display_check = now;
                if (OutputGeneration() != output_generation) {
                    (void)ApplyDisplay(settings, compositor, *desktop, output_generation);
                }
            }
            // Framebuffer du chargeur : seule sa resolution peut changer.
            if (display_ready && !managed && now - last_display_check >= 500) {
                last_display_check = now;
                aura::kernel::gfx::DisplayInfo latest;
                if (aura::kernel::sys::Display(latest).IsOk() &&
                    (latest.width != physical_width || latest.height != physical_height)) {
                    physical_width = latest.width;
                    physical_height = latest.height;
                    const gfx::DisplayLayout updated = gfx::LayoutFor(gfx::Size<std::int32_t>{
                        static_cast<std::int32_t>(physical_width),
                        static_cast<std::int32_t>(physical_height)});
                    const bool logical_changed = updated.logical.width != layout.logical.width ||
                                                 updated.logical.height != layout.logical.height;
                    layout = updated;
                    if (logical_changed) {
                        compositor.SetSize(layout.logical.width, layout.logical.height);
                        input::PublishScreenBounds(layout.logical.width, layout.logical.height);
                        // Le bureau replace les fenetres et previent chaque
                        // application par son rappel `resized`.
                        desktop->Resize(compositor);
                    }
                    desktop->InvalidateAll();
                    LogResolution(physical_width, physical_height, layout);
                }
            }

            aura::kernel::proc::Message message;
            while (process.Box().TryReceive(message)) {
                switch (message.kind) {
                case aura::kernel::proc::MessageKind::Input:
                    (void)desktop->Handle(DecodeInput(message, previous_buttons));
                    break;
                case aura::kernel::proc::MessageKind::AppOpen:
                    if (!OpenAppWindow(message)) LogLine("[display] fenetre applicative refusee\n");
                    break;
                case aura::kernel::proc::MessageKind::AppDamage:
                    if (AppWindow* app_window = FindAppWindow(message.sender)) {
                        desktop->InvalidateContent(*app_window->window);
                    }
                    break;
                case aura::kernel::proc::MessageKind::AppClose:
                    if (AppWindow* app_window = FindAppWindow(message.sender)) {
                        app::Release(message.sender);
                        CloseAppWindow(*app_window);
                    }
                    break;
                case aura::kernel::proc::MessageKind::DeviceEvent: {
                    aura::kernel::lib::BasicText<96> notification;
                    notification.AppendUnsigned(message.a);
                    notification.Append(" peripheriques detectes");
                    desktop->SetNotification(notification.View());
                    break;
                }
                default:
                    break;
                }
            }

            // Police changee (parametres, shell, test) : tout le texte change
            // de metriques, la scene entiere est a repeindre.
            if (gfx::FontGeneration() != font_generation) {
                font_generation = gfx::FontGeneration();
                desktop->InvalidateAll();
            }

            // Parametres : un entier compare, aucune lecture de fichier.
            const std::uint32_t latest_generation = config::Generation();
            if (latest_generation != generation) {
                generation = latest_generation;
                const config::SystemSettings latest = config::Current();
                if (aura::kernel::lib::StringView{latest.theme} != aura::kernel::lib::StringView{settings.theme}) {
                    desktop->SetTheme(ui::Theme::Named(aura::kernel::lib::StringView{latest.theme}));
                    greeter->SetTheme(ui::Theme::Named(aura::kernel::lib::StringView{latest.theme}));
                }
                if (FontSettingsChanged(latest, settings)) {
                    ApplyFonts(latest);
                }
                desktop->SetWallpaper(aura::kernel::lib::StringView{latest.wallpaper});
                desktop->SetMode(ModeOf(latest));
                pacer.Configure(latest.vsync ? gfx::VSyncMode::EveryRefresh
                                             : gfx::VSyncMode::Disabled);
                const bool display_changed = DisplaySettingsChanged(latest, settings);
                settings = latest;
                if (managed && display_ready && display_changed) {
                    (void)ApplyDisplay(settings, compositor, *desktop, output_generation);
                }
                RefreshClock(*desktop, settings);
            }

            if (now - last_clock >= 1000) {
                last_clock = now;
                RefreshClock(*desktop, settings);
            }
            if (now - last_status >= 5000) {
                last_status = now;
                RefreshStatus(*desktop);
                app::ReapSessions();
                (void)PruneAppWindows();
            }

            if (desktop->NeedsCompose() && pacer.DelayMs(now) == 0) {
                gfx::Damage presented;
                desktop->Compose(presented);
                if (presented.Pending() && !Present(compositor, presented) && !failed_present) {
                    failed_present = true;
                    LogLine("[display] presentation impossible\n");
                }
                pacer.MarkPresented(Now());
            }

            // Au repos, inutile de reveiller le compositeur a chaque
            // milliseconde ; une image en attente attend son creneau vsync.
            std::uint64_t delay = desktop->NeedsCompose() ? pacer.DelayMs(Now()) : 8;
            (void)aura::kernel::sys::Sleep(delay == 0 ? 1 : delay);
        }

        LogLine("[display] arret\n");
    }

    // ====================================================================
    // SERVICE DE SHELL
    // ====================================================================

    void ShellService(aura::kernel::proc::Process& process, void* argument) {
        (void)argument;
        SetPid(Service::Shell, process.Id());

        auto* host = new (static_cast<void*>(g_host_storage)) runtime::RuntimeHost();
        auto* session = new (static_cast<void*>(g_session_storage)) shell::Session();
        auto* interpreter =
            new (static_cast<void*>(g_interpreter_storage)) shell::lang::Interpreter();
        if (!session->InitialiseWith(host, *interpreter)) {
            LogLine("[shell] initialisation impossible\n");
            return;
        }
        host->SetSession(session);
        session->SetWorkingDirectory("/");
        LogLine("[shell] service demarre\n");

        // Une commande plus longue qu'un message arrive en morceaux
        // (SHELL_PARTIAL) : ils sont accumules jusqu'au dernier.
        constexpr std::size_t MAX_COMMAND = 64 * 1024;
        aura::kernel::lib::String pending;
        aura::kernel::proc::Pid pending_sender{};
        bool pending_overflow = false;

        std::uint64_t sequence = 1;
        const auto send = [&](aura::kernel::proc::Pid destination, const aura::kernel::proc::Message& response) {
            while (!aura::kernel::proc::Processes().Send(destination, response) && !process.StopRequested()) {
                (void)aura::kernel::sys::Yield();
            }
        };
        while (!process.StopRequested()) {
            aura::kernel::proc::Message message;
            if (!process.Box().TryReceive(message)) {
                // Dormir plutot que tourner en Yield : le service de shell est
                // presque toujours inactif.
                (void)aura::kernel::sys::Sleep(16);
                continue;
            }
            if (message.kind != aura::kernel::proc::MessageKind::Command) {
                continue;
            }
            if ((message.b & SHELL_SECRET) != 0) {
                // Saisie masquee arrivee hors d'une invite (delai depasse,
                // annulation) : jamais executee comme une commande.
                security::SecureZero(message.text, sizeof(message.text));
                continue;
            }

            const aura::kernel::lib::StringView piece{message.text};
            if (pending_sender.IsValid() && !(pending_sender == message.sender)) {
                // Un autre emetteur : la commande inachevee est abandonnee.
                pending.Clear();
                pending_overflow = false;
            }
            pending_sender = message.sender;
            if (pending.GetLength() + piece.Size() > MAX_COMMAND) {
                pending_overflow = true;
            } else {
                pending.Append(piece);
            }
            if ((message.b & SHELL_PARTIAL) != 0) continue;

            const aura::kernel::proc::Pid destination =
                message.sender.IsValid() ? message.sender : PidOf(Service::Display);
            pending_sender = aura::kernel::proc::Pid{};
            if (pending_overflow) {
                pending.Clear();
                pending_overflow = false;
                send(destination, MakeShellResponseWith(sequence++, "erreur: commande trop longue (64 Kio)\n",
                                                        SHELL_FINAL | SHELL_ERROR));
                continue;
            }

            // L'hote demandera un mot de passe a cet emetteur s'il est un
            // terminal ; un appel non interactif est refuse.
            host->SetRequester(message.sender, (message.b & SHELL_INTERACTIVE) != 0);
            aura::kernel::lib::String output;
            (void)session->ExecuteLine(pending.View(), output);
            pending.Clear();
            const bool clear = session->ConsumeClear();
            std::size_t error_offset = session->ErrorOffset();
            if (session->ExitRequested()) {
                output.Append("fin de session demandee ; le service reste actif\n");
            }
            if (error_offset > output.GetLength()) error_offset = output.GetLength();

            // Morceaux de 220 octets ; le diagnostic part dans ses propres
            // morceaux, marques SHELL_ERROR, pour etre colore par le terminal.
            std::size_t offset = 0;
            bool first = true;
            do {
                const std::size_t boundary = offset < error_offset ? error_offset : output.GetLength();
                const std::size_t remaining = boundary - offset;
                const std::size_t chunk = remaining < 220 ? remaining : 220;
                const bool final = offset + chunk >= output.GetLength();
                std::uint64_t flags = 0;
                if (final) flags |= SHELL_FINAL;
                if (first && clear) flags |= SHELL_CLEAR;
                if (offset >= error_offset && error_offset < output.GetLength()) flags |= SHELL_ERROR;
                send(destination, MakeShellResponseWith(
                                      sequence++, output.View().Sub(offset, chunk), flags));
                offset += chunk;
                first = false;
                if (final) break;
            } while (offset < output.GetLength());
        }

        LogLine("[shell] arret\n");
    }

    // ====================================================================
    // SERVICE D'ENTREE
    // ====================================================================

    /// Envoie un evenement au compositeur. Les clics et les touches ne
    /// doivent pas se perdre : on cede le processeur tant que sa boite est
    /// pleine, dans une limite raisonnable.
    void Deliver(const ui::Event& event) {

        const aura::kernel::proc::Message message = MakeInputMessage(event);
        for (int attempt = 0; attempt < 64; ++attempt) {
            if (SendTo(Service::Display, message)) return;
            if (event.type == ui::EventType::MouseMove) return;
            (void)aura::kernel::sys::Yield();
        }
    }

    [[nodiscard]] input::Layout LayoutOf(const config::SystemSettings& settings) {
        return aura::kernel::lib::StringView{settings.keyboard} == aura::kernel::lib::StringView{"qwerty"}
                   ? input::Layout::Qwerty
                   : input::Layout::Azerty;
    }

    /**
     * Seul lecteur de la file d'entree du noyau. Les enregistrements bruts
     * sont confies au gestionnaire d'entree, qui produit les evenements
     * complets ; les deplacements consecutifs sont fusionnes pour que le
     * compositeur recoive au plus une position par lot.
     */
    void InputService(aura::kernel::proc::Process& process, void* argument) {
        (void)argument;
        SetPid(Service::Input, process.Id());
        runtime::InputState& state = runtime::SharedInput();
        LogLine("[input] service demarre\n");

        input::Manager manager;
        manager.SetLayout(LayoutOf(config::Current()));
        std::uint32_t generation = config::Generation();

        while (!process.StopRequested()) {
            const std::uint32_t latest = config::Generation();
            if (latest != generation) {
                generation = latest;
                manager.SetLayout(LayoutOf(config::Current()));
            }
            const gfx::Size<std::int32_t> bounds = input::ScreenBounds();
            manager.SetBounds(bounds.width, bounds.height);
            manager.SetRotation(input::ScreenRotation());

            bool received = false;
            bool pending_move = false;
            ui::Event move{};
            aura::kernel::input::RawEvent raw;
            while (aura::kernel::sys::PollInput(raw).value != 0) {
                received = true;
                const input::Manager::Batch batch = manager.Translate(raw);
                for (std::size_t index = 0; index < batch.count; ++index) {
                    const ui::Event& event = batch.events[index];
                    if (event.type == ui::EventType::MouseMove) {
                        move = event;
                        pending_move = true;
                        continue;
                    }
                    if (pending_move) {
                        Deliver(move);
                        pending_move = false;
                    }
                    Deliver(event);
                }
            }
            if (pending_move) Deliver(move);

            // Mouvements continus (stick de manette).
            const input::Manager::Batch ticked = manager.Tick(Now());
            for (std::size_t index = 0; index < ticked.count; ++index) {
                Deliver(ticked.events[index]);
            }

            if (!received) {
                (void)aura::kernel::sys::Sleep(4);
                continue;
            }
            // Photographie partagee pour le shell (souris.get_position...).
            state.x = manager.Cursor().x;
            state.y = manager.Cursor().y;
            state.buttons = manager.Buttons();
            state.last_key = static_cast<std::uint32_t>(manager.LastKey());
            state.valid = true;
        }

        LogLine("[input] arret\n");
    }

    // ====================================================================
    // SERVICE DE PERIPHERIQUES
    // ====================================================================

    void DeviceService(aura::kernel::proc::Process& process, void* argument) {
        (void)argument;
        SetPid(Service::Device, process.Id());
        LogLine("[device] service demarre\n");

        std::uint32_t previous = 0;
        while (!process.StopRequested()) {
            const std::uint32_t count =
                CountRecords<aura::kernel::sys::DeviceRecord>(aura::kernel::sys::Number::DeviceList);
            if (count != previous) {
                previous = count;
                aura::kernel::proc::Message message;
                message.kind = aura::kernel::proc::MessageKind::DeviceEvent;
                message.sender = Self();
                message.a = count;
                (void)SendTo(Service::Display, message);

                aura::kernel::lib::BasicText<64> line;
                line.Append("[device] peripheriques detectes : ");
                line.AppendUnsigned(count);
                line.Append('\n');
                LogLine(line.View());
            }
            (void)aura::kernel::sys::Sleep(2000);
        }

        LogLine("[device] arret\n");
    }

    struct ServiceEntry {
        Service service;
        const char* name;
        aura::kernel::proc::Entry entry;
    };

    constexpr ServiceEntry SERVICES[] = {
        {Service::Display, "display", &DisplayService},
        {Service::Shell, "shell", &ShellService},
        {Service::Input, "input", &InputService},
        {Service::Device, "device", &DeviceService},
    };

} /* namespace */

// ============================================================================
// REGISTRE ET DEMARRAGE
// ============================================================================

Registry& Services() {
    return g_registry;
}

aura::kernel::proc::Pid PidOf(Service service) {
    switch (service) {
    case Service::Display: return g_registry.display;
    case Service::Shell: return g_registry.shell;
    case Service::Input: return g_registry.input;
    case Service::Device: return g_registry.device;
    case Service::None: break;
    }
    return aura::kernel::proc::Pid{};
}

void SetPid(Service service, aura::kernel::proc::Pid pid) {
    switch (service) {
    case Service::Display: g_registry.display = pid; break;
    case Service::Shell: g_registry.shell = pid; break;
    case Service::Input: g_registry.input = pid; break;
    case Service::Device: g_registry.device = pid; break;
    case Service::None: break;
    }
}

const char* NameOf(Service service) {
    for (const ServiceEntry& entry : SERVICES) {
        if (entry.service == service) return entry.name;
    }
    return "none";
}

bool LaunchBackend(Service service, aura::kernel::proc::Pid& pid) {
    const aura::kernel::proc::Pid existing = PidOf(service);
    const aura::kernel::proc::Process* running =
        existing.IsValid() ? aura::kernel::proc::Processes().Find(existing) : nullptr;
    if (running != nullptr && (running->State() == aura::kernel::proc::ProcessState::Starting ||
                               running->State() == aura::kernel::proc::ProcessState::Running)) {
        pid = existing;
        return true;
    }
    for (const ServiceEntry& entry : SERVICES) {
        if (entry.service != service) continue;
        aura::kernel::proc::Process* process = aura::kernel::proc::Processes().Start(
            entry.name, entry.entry, nullptr, aura::kernel::sched::PRIORITY_NORMAL);
        if (process == nullptr) return false;
        SetPid(service, process->Id());
        pid = process->Id();
        return true;
    }
    return false;
}

void StopAllBackends() {
    for (const ServiceEntry& entry : SERVICES) {
        aura::kernel::proc::Process* process = aura::kernel::proc::Processes().Find(PidOf(entry.service));
        if (process != nullptr) process->RequestStop();
    }
}

bool StartAll() {
    if (g_started) {
        return true;
    }
    g_started = true;
    for (const ServiceEntry& entry : SERVICES) {
        aura::kernel::proc::Pid pid{};
        if (!LaunchBackend(entry.service, pid)) return false;
    }
    return true;
}

} /* namespace aura::service */
