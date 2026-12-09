#include "app/application.hpp"

#include "config/flat_json.hpp"
#include "memory/sync/atomic.hpp"
#include "proc/process.hpp"
#include "sched/runtime.hpp"
#include "service/protocol.hpp"
#include "service/services.hpp"
#include "sys/abi.hpp"

namespace aura::app {

extern "C" const Descriptor __user_apps_start[];
extern "C" const Descriptor __user_apps_end[];

namespace {

    // Capacite d'une surface applicative. Elle couvre le contenu client
    // maximal d'une fenetre : 900x560 moins les deux pixels de bord et les
    // 34 pixels de barre de titre, soit 898x526. Deux pixels de marge evitent
    // de recaler le canevas pour un arrondi.
    constexpr std::int32_t APP_WIDTH = 900;
    constexpr std::int32_t APP_HEIGHT = 528;

    struct Session {
        alignas(Context) unsigned char context[sizeof(Context)]{};
        std::uint32_t* surface = nullptr;
        kernel::proc::Pid pid{};
        kernel::memory::Atomic<bool> used{false};
        core::BasicText<128> argument{};
        const Descriptor* descriptor = nullptr;
    };

    alignas(16) std::uint32_t g_surfaces[MAX_SESSIONS][
        static_cast<std::size_t>(APP_WIDTH) * APP_HEIGHT]{};
    Session g_sessions[MAX_SESSIONS]{};

    [[nodiscard]] std::size_t AppCount() {
        const auto first = reinterpret_cast<std::uintptr_t>(__user_apps_start);
        const auto last = reinterpret_cast<std::uintptr_t>(__user_apps_end);
        if (last <= first) return 0;
        return (last - first) / sizeof(Descriptor);
    }

    [[noreturn]] void AppTrampoline(kernel::proc::Process& process, void* argument) {
        auto* context = static_cast<Context*>(argument);
        if (context != nullptr) {
            context->OpenWindow(context->GetDescriptor().name);
            if (context->GetDescriptor().entry != nullptr) {
                context->GetDescriptor().entry(*context);
            }
            kernel::proc::Message close;
            close.kind = kernel::proc::MessageKind::AppClose;
            close.sender = process.Id();
            context->SendDisplay(close);
        }
        process.RequestStop();
        kernel::sched::Exit();
    }

    [[nodiscard]] Session* AllocateSession() {
        for (Session& session : g_sessions) {
            // Le shell et le bureau peuvent lancer une application en meme
            // temps : la reservation doit etre unique, pas un test suivi d'une
            // ecriture.
            if (!session.used.Exchange(
                    true, kernel::memory::MemoryOrder::AcquireRelease)) {
                return &session;
            }
        }
        return nullptr;
    }

    [[nodiscard]] std::size_t SessionIndex(const Session* session) {
        return static_cast<std::size_t>(session - g_sessions);
    }

    /// Rend la session libre. Les champs sont effaces *avant* le drapeau :
    /// un autre cœur qui reserve la place des l'echange doit voir une session
    /// entierement remise a zero.
    void ReleaseSession(Session& session) {
        session.pid = kernel::proc::Pid{};
        session.surface = nullptr;
        session.descriptor = nullptr;
        session.argument.Clear();
        session.used.Store(false, kernel::memory::MemoryOrder::Release);
    }

    [[nodiscard]] core::StringView Extension(core::StringView path) {
        std::size_t dot = path.Size();
        for (std::size_t index = path.Size(); index != 0; --index) {
            if (path[index - 1] == '.') { dot = index - 1; break; }
        }
        return dot < path.Size() ? path.Sub(dot + 1, path.Size() - dot - 1)
                                 : core::StringView{};
    }

} /* namespace */

Context::Context(const Descriptor& descriptor, std::uint32_t* pixels,
                 std::int32_t width, std::int32_t height, std::int32_t slot,
                 kernel::proc::Pid display, core::StringView argument)
    : m_descriptor(descriptor),
      m_canvas(pixels, width, height, width),
      m_width(width),
      m_height(height),
      m_capacity_width(width),
      m_capacity_height(height),
      m_slot(slot),
      m_display(display) {
    SetArgument(argument);
}

kernel::proc::Pid Context::Pid() const {
    kernel::proc::Process* process = kernel::proc::Processes().Current();
    return process != nullptr ? process->Id() : kernel::proc::Pid{};
}

void Context::RequestClose() {
    kernel::proc::Message close;
    close.kind = kernel::proc::MessageKind::AppClose;
    (void)SendDisplay(close);
    kernel::proc::Process* process = kernel::proc::Processes().Current();
    if (process != nullptr) process->RequestStop();
}

bool Context::SendDisplay(const kernel::proc::Message& message) {
    return SendTo(m_display, message);
}

bool Context::SendShell(const kernel::proc::Message& message) {
    return SendTo(service::Services().shell, message);
}

bool Context::SendTo(kernel::proc::Pid pid, const kernel::proc::Message& message) {
    if (!pid.IsValid()) return false;
    return kernel::proc::Processes().Send(pid, message);
}

void Context::Damage() {
    m_damage_pending = true;
}

void Context::FlushDamage() {
    if (!m_damage_pending) {
        return;
    }
    m_damage_pending = false;
    kernel::proc::Message message;
    message.kind = kernel::proc::MessageKind::AppDamage;
    message.a = reinterpret_cast<std::uintptr_t>(m_canvas.Pixels());
    message.d = reinterpret_cast<std::uintptr_t>(&m_draw_sequence);
    (void)SendDisplay(message);
}

void Context::Resize(std::int32_t width, std::int32_t height) {
    if (width <= 0 || height <= 0) return;
    if (width > m_capacity_width) width = m_capacity_width;
    if (height > m_capacity_height) height = m_capacity_height;
    if (width == m_width && height == m_height) return;
    m_width = width;
    m_height = height;
    m_canvas.SetSize(width, height);
    (void)OpenWindow(m_title.View());
}

bool Context::OpenWindow(core::StringView title) {
    if (title.Data() != m_title.CStr()) {
        m_title.Assign(title);
    }
    kernel::proc::Message message;
    message.kind = kernel::proc::MessageKind::AppOpen;
    message.a = reinterpret_cast<std::uintptr_t>(m_canvas.Pixels());
    message.b = static_cast<std::uint64_t>(m_width);
    message.c = static_cast<std::uint64_t>(m_height);
    message.d = reinterpret_cast<std::uintptr_t>(&m_draw_sequence);
    message.SetText(title.Data());
    // Une (re)ouverture de fenetre peut reinitialiser la surface cote
    // compositeur : l'application doit redessiner avant de signaler son damage.
    m_damage_pending = true;
    return SendDisplay(message);
}

std::size_t Count() {
    return AppCount();
}

const Descriptor* At(std::size_t index) {
    if (index >= AppCount()) return nullptr;
    return &__user_apps_start[index];
}

const Descriptor* Find(core::StringView id) {
    for (std::size_t index = 0; index < AppCount(); ++index) {
        if (core::StringView{__user_apps_start[index].id} == id) {
            return &__user_apps_start[index];
        }
    }
    return nullptr;
}

bool Launch(core::StringView id, core::StringView argument, kernel::proc::Pid& pid,
            core::Text& error) {
    error.Clear();
    const Descriptor* descriptor = Find(id);
    if (descriptor == nullptr) {
        error.Append("application inconnue : ");
        error.Append(id);
        return false;
    }
    Session* session = AllocateSession();
    if (session == nullptr) {
        error.Append("nombre maximal d'applications atteint");
        return false;
    }

    session->surface = g_surfaces[SessionIndex(session)];
    session->descriptor = descriptor;
    session->argument.Assign(argument);
    session->pid = kernel::proc::Pid{};

    auto* context = new (static_cast<void*>(session->context))
        Context(*descriptor, session->surface, APP_WIDTH, APP_HEIGHT,
                static_cast<std::int32_t>(SessionIndex(session)),
                service::Services().display, session->argument.View());

    kernel::proc::Process* process = kernel::proc::Processes().Start(
        descriptor->id, &AppTrampoline, context, kernel::sched::PRIORITY_NORMAL);
    if (process == nullptr) {
        ReleaseSession(*session);
        error.Append("lancement du processus impossible");
        return false;
    }
    session->pid = process->Id();
    pid = session->pid;
    return true;
}

void Release(kernel::proc::Pid pid) {
    if (!pid.IsValid()) return;
    for (Session& session : g_sessions) {
        if (session.used.Load(kernel::memory::MemoryOrder::Acquire) &&
            session.pid == pid) {
            ReleaseSession(session);
            return;
        }
    }
}

void ReapSessions() {
    for (Session& session : g_sessions) {
        if (!session.used.Load(kernel::memory::MemoryOrder::Acquire) ||
            !session.pid.IsValid()) {
            continue;
        }
        const kernel::proc::Process* process =
            kernel::proc::Processes().Find(session.pid);
        if (process == nullptr ||
            process->State() == kernel::proc::ProcessState::Exited ||
            process->State() == kernel::proc::ProcessState::Failed) {
            ReleaseSession(session);
        }
    }
}

const Descriptor* CandidatesFor(core::StringView path, const Descriptor*& first,
                                std::size_t& count) {
    const core::StringView extension = Extension(path);
    first = nullptr;
    count = 0;
    for (std::size_t index = 0; index < AppCount(); ++index) {
        const Descriptor& descriptor = __user_apps_start[index];
        if (config::ListContains(core::StringView{descriptor.extensions}, extension)) {
            if (first == nullptr) first = &descriptor;
            ++count;
        }
    }
    return first;
}

void Run(Context& context, Application& application) {
    (void)context.GetDescriptor();
    gfx::Canvas& canvas = context.Canvas();
    std::uint8_t previous_buttons = 0;
    while (true) {
        kernel::proc::Process* process = kernel::proc::Processes().Current();
        if (process != nullptr && process->StopRequested()) break;

        kernel::proc::Message message;
        while (process != nullptr && process->Box().TryReceive(message)) {
            if (message.kind == kernel::proc::MessageKind::Input) {
                ui::Event event;
                if (message.a == static_cast<std::uint64_t>(service::InputKind::Key)) {
                    const auto flags = message.c;
                    event = ui::KeyEvent(
                        static_cast<ui::Key>(message.b),
                        (flags & service::INPUT_PRESSED) != 0,
                        static_cast<std::uint32_t>(message.d),
                        (flags & service::INPUT_SHIFT) != 0,
                        (flags & service::INPUT_CONTROL) != 0,
                        (flags & service::INPUT_ALT) != 0);
                } else {
                    const auto packed = static_cast<std::uint32_t>(message.c);
                    const auto buttons = static_cast<std::uint8_t>(message.b);
                    ui::EventType type = ui::EventType::MouseMove;
                    if ((buttons & ~previous_buttons) != 0) {
                        type = ui::EventType::MouseDown;
                    } else if ((previous_buttons & ~buttons) != 0) {
                        type = ui::EventType::MouseUp;
                    } else if (message.d != 0) {
                        type = ui::EventType::Wheel;
                    }
                    previous_buttons = buttons;
                    event = ui::MouseEvent(
                        type,
                        gfx::Point<std::int32_t>{static_cast<std::int16_t>(packed >> 16),
                                   static_cast<std::int16_t>(packed & 0xFFFFu)},
                        buttons);
                    event.wheel = static_cast<std::int32_t>(
                        static_cast<std::int64_t>(message.d));
                }
                if (application.OnEvent(event)) {
                    context.Damage();
                }
            } else {
                application.OnMessage(message);
            }
        }

        application.OnTick(static_cast<std::uint64_t>(kernel::sys::UptimeMs().value));

        // Dessiner uniquement sur demande : une application au repos ne doit
        // ni consommer de CPU ni reveiller le compositeur 60 fois par seconde.
        if (context.NeedsRedraw()) {
            context.BeginDraw();
            application.Draw(canvas);
            context.EndDraw();
            context.FlushDamage();
        }
        (void)kernel::sys::Sleep(16);
    }
    context.RequestClose();
}

} /* namespace aura::app */
