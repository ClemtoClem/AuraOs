#include "service/protocol.hpp"
#include "service/services.hpp"

#include "hal/rtc.hpp"
#include "gfx/display_layout.hpp"
#include "hal/timer.hpp"
#include "input/event.hpp"
#include "kernel/console.hpp"
#include "proc/process.hpp"
#include "runtime/host.hpp"
#include "runtime/input_state.hpp"
#include "sched/runtime.hpp"
#include "shell/session.hpp"
#include "sys/abi.hpp"
#include "ui/desktop.hpp"
#include "ui/terminal_view.hpp"
#include "ui/widgets.hpp"

namespace aura::service {

namespace {

    constinit Registry g_registry{};
    constinit bool g_started = false;

    constexpr std::size_t WINDOW_MARGIN = 24;
    constexpr std::int32_t MAX_LOGICAL_WIDTH = 1920;
    constexpr std::int32_t MAX_LOGICAL_HEIGHT = 1080;

    /// Tampon de composition statique : il n'y a qu'un ecran, et le reserver
    /// en .bss evite de dependre du chemin des grandes allocations a chaque
    /// demarrage du compositeur. Le fichier binaire n'en grossit pas.
    alignas(16) std::uint32_t g_composition[
        static_cast<std::size_t>(MAX_LOGICAL_WIDTH) * MAX_LOGICAL_HEIGHT]{};

    alignas(ui::Window) std::uint8_t g_window_storage[sizeof(ui::Window)]{};
    alignas(ui::TerminalView) std::uint8_t g_terminal_storage[sizeof(ui::TerminalView)]{};
    alignas(ui::Desktop) std::uint8_t g_desktop_storage[sizeof(ui::Desktop)]{};
    alignas(runtime::RuntimeHost) std::uint8_t g_host_storage[sizeof(runtime::RuntimeHost)]{};
    alignas(shell::Session) std::uint8_t g_session_storage[sizeof(shell::Session)]{};
    alignas(shell::lang::Interpreter) std::uint8_t g_interpreter_storage[
        sizeof(shell::lang::Interpreter)]{};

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

    void OnTerminalSubmit(void* context, core::StringView line) {
        (void)context;
        kernel::proc::Message message = MakeCommandMessage(line);
        if (!SendTo(Service::Shell, message)) {
            (void)SendTo(Service::Display,
                        MakeShellResponse(0, "shell indisponible\n", true, false));
        }
    }

    void OnWindowClose(void* context, ui::Window& window) {
        (void)context;
        (void)window;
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
            gfx::Size{static_cast<std::int32_t>(info.width),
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
        gfx::Canvas compositor{pixels, surface_width, surface_height, surface_width};

        LogLine("[display] tampon alloue, construction interface\n");
        auto* window = new (static_cast<void*>(g_window_storage)) ui::Window("Terminal");
        auto* terminal = new (static_cast<void*>(g_terminal_storage)) ui::TerminalView();
        auto* desktop = new (static_cast<void*>(g_desktop_storage)) ui::Desktop();

        LogLine("[display] widgets construits\n");
        desktop->Initialise(compositor);
        ui::TerminalView::Builder(*terminal, desktop->GetTheme())
            .Prompt("aura> ")
            .Submit(&OnTerminalSubmit, nullptr)
            .Build();
        terminal->WriteLine("AuraOS 0.2 - shell objets");
        terminal->WriteLine("Tapez help() pour la liste des commandes.");
        terminal->WriteLine("Les services tournent en processus asynchrones.");
        terminal->WriteLine("");
        ui::Window::Builder(*window, desktop->GetTheme())
            .Title("Terminal - Aura Shell")
            .Content(*terminal)
            .Close(&OnWindowClose, nullptr)
            .Build();

        const std::int32_t chrome = 34 + 44;
        const std::int32_t width = surface_width - 300;
        const std::int32_t height = surface_height - chrome - 24;
        const std::int32_t window_height = height > 200 ? height : surface_height - 140;
        window->Arrange(gfx::Rect{WINDOW_MARGIN, 34 + 16, width, window_height});
        if (desktop->AddWindow(*window) == nullptr) {
            LogLine("[display] fenetre refusee\n");
            return;
        }
        terminal->SetFocus(true);
        desktop->SetLauncherWindow(*window);
        desktop->SetUptime("uptime : demarrage");
        desktop->SetMemory("memoire : -");

        std::uint8_t previous_buttons = 0;
        std::uint64_t last_clock = 0;
        std::uint64_t last_draw = 0;
        bool failed_present = false;
        bool dirty = true;

        LogLine("[display] boucle de composition\n");
        while (!process.StopRequested()) {
            kernel::proc::Message message;
            while (process.Box().TryReceive(message)) {
                if (message.kind == kernel::proc::MessageKind::Input) {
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
                        const gfx::Point point = layout.ToLogical(gfx::Point{x, y});

                        const std::uint8_t appeared = static_cast<std::uint8_t>(buttons & ~previous_buttons);
                        const std::uint8_t released = static_cast<std::uint8_t>(previous_buttons & ~buttons);
                        if (appeared != 0) {
                            dirty = desktop->Handle(ui::MouseEvent(ui::EventType::MouseDown,
                                                                   point, buttons)) || dirty;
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
                } else if (message.kind == kernel::proc::MessageKind::Response) {
                    if ((message.b & SHELL_CLEAR) != 0) {
                        terminal->Clear();
                    }
                    terminal->Write(core::StringView{message.text});
                    if ((message.b & SHELL_FINAL) != 0) {
                        terminal->SetBusy(false);
                        terminal->WriteLine("");
                    }
                    dirty = true;
                } else if (message.kind == kernel::proc::MessageKind::DeviceEvent) {
                    core::BasicText<96> notification;
                    notification.Append("peripheriques : ");
                    notification.AppendUnsigned(message.a);
                    desktop->SetNotification(notification.View());
                    dirty = true;
                }
            }

            const std::uint64_t now = static_cast<std::uint64_t>(kernel::sys::UptimeMs().value);
            if (now - last_clock >= 1000) {
                last_clock = now;
                HAL::Rtc::DateTime date;
                if (HAL::Rtc::Read(date)) {
                    core::BasicText<16> clock;
                    clock.AppendUnsigned(date.hour);
                    clock.Append(':');
                    if (date.minute < 10) clock.Append('0');
                    clock.AppendUnsigned(date.minute);
                    desktop->SetClock(clock.View());
                }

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
                dirty = true;
            }

            if (dirty || now - last_draw >= 250) {
                last_draw = now;
                desktop->Draw();
                const auto presented = kernel::sys::Present(
                    pixels, static_cast<std::uint32_t>(surface_width),
                    static_cast<std::uint32_t>(surface_height),
                    static_cast<std::uint32_t>(surface_width * 4));
                if (!presented.IsOk() && !failed_present) {
                    failed_present = true;
                    LogLine("[display] presentation impossible\n");
                }
                dirty = false;
            }

            (void)kernel::sys::Sleep(10);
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

        const char* banner =
            "Aura Shell pret. Commandes : help(), system.info(), device.list(), "
            "file.read(path), service.list().\n";
        std::uint64_t sequence = 1;
        (void)SendTo(Service::Display,
                     MakeShellResponse(sequence++, core::StringView{banner}, true, false));

        LogLine("[shell] boucle de commandes\n");
        while (!process.StopRequested()) {
            kernel::proc::Message message;
            if (!process.Box().TryReceive(message)) {
                (void)kernel::sys::Yield();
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
                while (!SendTo(Service::Display, response) && !process.StopRequested()) {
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

        while (!process.StopRequested()) {
            kernel::input::Event event;
            const auto polled = kernel::sys::PollInput(event);
            if (!polled.IsOk() || polled.value == 0) {
                (void)kernel::sys::Sleep(4);
                continue;
            }

            kernel::proc::Message message;
            if (event.type == kernel::input::EventType::Key) {
                state.last_key = event.code;
                message = MakeKeyMessage(static_cast<std::uint16_t>(event.code),
                                         event.code, event.pressed,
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
