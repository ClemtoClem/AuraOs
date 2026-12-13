#include "app/application.hpp"

#include "config/flat_json.hpp"
#include "gfx/font_system.hpp"
#include "memory/sync/atomic.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "proc/process.hpp"
#include "sched/runtime.hpp"
#include "service/protocol.hpp"
#include "sys/abi.hpp"

namespace aura::app {

extern "C" const Descriptor __user_apps_start[];
extern "C" const Descriptor __user_apps_end[];

namespace {

    // ------------------------------------------------------------------
    // Reservoir de surfaces
    // ------------------------------------------------------------------
    // Les surfaces sont decoupees en blocs de 64 Ki pixels (256 Kio). Une
    // fenetre par defaut (900x528) en prend 8 ; une fenetre agrandie en
    // 1920x1080 logique, 30. Le reservoir de 24 Mio remplace huit surfaces
    // fixes de 900x528 : meme ordre de grandeur, mais une fenetre peut
    // desormais etre agrandie sans etre etiree.
    constexpr std::size_t CHUNK_PIXELS = 64 * 1024;
    constexpr std::size_t CHUNK_COUNT = 96;
    constexpr std::int32_t DEFAULT_WIDTH = 900;
    constexpr std::int32_t DEFAULT_HEIGHT = 528;

    alignas(64) std::uint32_t g_pool[CHUNK_PIXELS * CHUNK_COUNT]{};
    bool g_chunk_used[CHUNK_COUNT]{};
    constinit aura::kernel::memory::Spinlock g_pool_lock{};

    [[nodiscard]] std::size_t ChunksFor(std::size_t pixels) {
        return (pixels + CHUNK_PIXELS - 1) / CHUNK_PIXELS;
    }

    /// Premier emplacement libre de `chunks` blocs contigus.
    [[nodiscard]] std::uint32_t* AllocateSurface(std::size_t chunks) {
        if (chunks == 0 || chunks > CHUNK_COUNT) return nullptr;
        const aura::kernel::memory::LockGuard guard(g_pool_lock);
        std::size_t run = 0;
        for (std::size_t index = 0; index < CHUNK_COUNT; ++index) {
            run = g_chunk_used[index] ? 0 : run + 1;
            if (run == chunks) {
                const std::size_t first = index + 1 - chunks;
                for (std::size_t chunk = first; chunk <= index; ++chunk) g_chunk_used[chunk] = true;
                return g_pool + first * CHUNK_PIXELS;
            }
        }
        return nullptr;
    }

    void FreeSurface(std::uint32_t* pixels, std::size_t capacity) {
        if (pixels == nullptr || capacity == 0) return;
        const auto first = static_cast<std::size_t>(pixels - g_pool) / CHUNK_PIXELS;
        const std::size_t chunks = ChunksFor(capacity);
        const aura::kernel::memory::LockGuard guard(g_pool_lock);
        for (std::size_t chunk = first; chunk < first + chunks && chunk < CHUNK_COUNT; ++chunk) {
            g_chunk_used[chunk] = false;
        }
    }

    // ------------------------------------------------------------------
    // Sessions
    // ------------------------------------------------------------------
    struct Session {
        alignas(64) unsigned char storage[APP_STORAGE]{};
        alignas(Context) unsigned char context[sizeof(Context)]{};
        Context* live = nullptr;
        aura::kernel::proc::Pid pid{};
        aura::kernel::memory::Atomic<bool> used{false};
        aura::kernel::lib::BasicText<128> argument{};
        const Descriptor* descriptor = nullptr;
    };

    Session g_sessions[MAX_SESSIONS]{};

    [[nodiscard]] std::size_t AppCount() {
        const auto first = reinterpret_cast<std::uintptr_t>(__user_apps_start);
        const auto last = reinterpret_cast<std::uintptr_t>(__user_apps_end);
        if (last <= first) return 0;
        return (last - first) / sizeof(Descriptor);
    }

    void AppTrampoline(aura::kernel::proc::Process& process, void* argument) {
        auto* context = static_cast<Context*>(argument);
        if (context != nullptr) {
            context->OpenWindow(context->GetDescriptor().name);
            if (context->GetDescriptor().entry != nullptr) {
                context->GetDescriptor().entry(*context);
            }
            aura::kernel::proc::Message close;
            close.kind = aura::kernel::proc::MessageKind::AppClose;
            close.sender = process.Id();
            context->SendDisplay(close);
        }
        // Rendre la main est essentiel : le trampoline du gestionnaire de
        // processus marque alors l'etat `Exited` et le code de sortie. Un
        // `Exit` direct laisserait le processus `Running` avec un fil mort ;
        // `init` le prendrait pour un echec et relancerait l'application.
    }

    [[nodiscard]] Session* AllocateSession() {
        for (Session& session : g_sessions) {
            // Le shell et le bureau peuvent lancer une application en meme
            // temps : la reservation doit etre unique, pas un test suivi d'une
            // ecriture.
            if (!session.used.Exchange(true, aura::kernel::memory::MemoryOrder::AcquireRelease)) {
                return &session;
            }
        }
        return nullptr;
    }

    /// Rend la session libre. Les champs sont effaces *avant* le drapeau :
    /// un autre cœur qui reserve la place des l'echange doit voir une session
    /// entierement remise a zero.
    void ReleaseSession(Session& session) {
        if (session.live != nullptr) {
            session.live->~Context();
            session.live = nullptr;
        }
        session.pid = aura::kernel::proc::Pid{};
        session.descriptor = nullptr;
        session.argument.Clear();
        session.used.Store(false, aura::kernel::memory::MemoryOrder::Release);
    }

    [[nodiscard]] aura::kernel::lib::StringView Extension(aura::kernel::lib::StringView path) {
        std::size_t dot = path.Size();
        for (std::size_t index = path.Size(); index != 0; --index) {
            if (path[index - 1] == '.') { dot = index - 1; break; }
            if (path[index - 1] == '/') break;
        }
        return dot < path.Size() ? path.Sub(dot + 1, path.Size() - dot - 1)
                                 : aura::kernel::lib::StringView{};
    }

} /* namespace */

// ============================================================================
// CONTEXTE
// ============================================================================

Context::Context(const Descriptor& descriptor, std::uint32_t* pixels, std::size_t capacity,
                 std::int32_t width, std::int32_t height, std::int32_t slot,
                 aura::kernel::proc::Pid display, aura::kernel::lib::StringView argument, void* storage)
    : m_descriptor(descriptor),
      m_canvas(pixels, width, height, width),
      m_pixels(pixels),
      m_capacity(capacity),
      m_width(width),
      m_height(height),
      m_slot(slot),
      m_display(display),
      m_storage(storage) {
    SetArgument(argument);
}

aura::kernel::proc::Pid Context::Pid() const {
    aura::kernel::proc::Process* process = aura::kernel::proc::Processes().Current();
    return process != nullptr ? process->Id() : aura::kernel::proc::Pid{};
}

void Context::RequestClose() {
    aura::kernel::proc::Message close;
    close.kind = aura::kernel::proc::MessageKind::AppClose;
    (void)SendDisplay(close);
    aura::kernel::proc::Process* process = aura::kernel::proc::Processes().Current();
    if (process != nullptr) process->RequestStop();
}

bool Context::SendDisplay(const aura::kernel::proc::Message& message) {
    return SendTo(m_display, message);
}

bool Context::SendShell(const aura::kernel::proc::Message& message) {
    return SendTo(service::Services().shell, message);
}

bool Context::SendTo(aura::kernel::proc::Pid pid, const aura::kernel::proc::Message& message) {
    if (!pid.IsValid()) return false;
    aura::kernel::proc::Message stamped = message;
    if (!stamped.sender.IsValid()) stamped.sender = Pid();
    return aura::kernel::proc::Processes().Send(pid, stamped);
}

void Context::FlushDamage() {
    if (!m_damage_pending) {
        return;
    }
    m_damage_pending = false;
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::AppDamage;
    message.a = reinterpret_cast<std::uintptr_t>(m_canvas.Pixels());
    message.d = reinterpret_cast<std::uintptr_t>(&m_draw_sequence);
    (void)SendDisplay(message);
}

void Context::Resize(std::int32_t width, std::int32_t height) {
    if (width <= 0 || height <= 0) return;
    if (width == m_width && height == m_height) return;
    auto needed = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (needed > m_capacity) {
        // Plus grand que la surface actuelle : on en reserve une nouvelle
        // avant de rendre l'ancienne. A defaut, on garde l'ancienne et le
        // compositeur etirera une image un peu plus petite.
        const std::size_t chunks = ChunksFor(needed);
        std::uint32_t* larger = AllocateSurface(chunks);
        if (larger != nullptr) {
            FreeSurface(m_pixels, m_capacity);
            m_pixels = larger;
            m_capacity = chunks * CHUNK_PIXELS;
        } else {
            while (needed > m_capacity && width > 16 && height > 16) {
                width = (width * 15) / 16;
                height = (height * 15) / 16;
                needed = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
            }
        }
    }
    m_width = width;
    m_height = height;
    m_canvas = gfx::Canvas{m_pixels, width, height, width};
    m_damage_pending = true;
    (void)OpenWindow(m_title.View());
}

bool Context::OpenWindow(aura::kernel::lib::StringView title) {
    if (title.Data() != m_title.CStr()) {
        m_title.Assign(title);
    }
    aura::kernel::proc::Message message;
    message.kind = aura::kernel::proc::MessageKind::AppOpen;
    message.a = reinterpret_cast<std::uintptr_t>(m_canvas.Pixels());
    message.b = static_cast<std::uint64_t>(m_width);
    message.c = static_cast<std::uint64_t>(m_height);
    message.d = reinterpret_cast<std::uintptr_t>(&m_draw_sequence);
    message.SetText(m_title.CStr());
    // Une (re)ouverture de fenetre peut reinitialiser la surface cote
    // compositeur : l'application doit redessiner avant de signaler son damage.
    m_damage_pending = true;
    return SendDisplay(message);
}

// ============================================================================
// REGISTRE
// ============================================================================

std::size_t Count() {
    return AppCount();
}

const Descriptor* At(std::size_t index) {
    if (index >= AppCount()) return nullptr;
    return &__user_apps_start[index];
}

const Descriptor* Find(aura::kernel::lib::StringView id) {
    for (std::size_t index = 0; index < AppCount(); ++index) {
        if (aura::kernel::lib::StringView{__user_apps_start[index].id} == id) {
            return &__user_apps_start[index];
        }
    }
    return nullptr;
}

const Descriptor* DescriptorOf(aura::kernel::proc::Pid pid) {
    if (!pid.IsValid()) return nullptr;
    for (const Session& session : g_sessions) {
        if (session.used.Load(aura::kernel::memory::MemoryOrder::Acquire) && session.pid == pid) {
            return session.descriptor;
        }
    }
    return nullptr;
}

bool Launch(aura::kernel::lib::StringView id, aura::kernel::lib::StringView argument, aura::kernel::proc::Pid& pid,
            aura::kernel::lib::Text& error) {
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
    const std::size_t chunks =
        ChunksFor(static_cast<std::size_t>(DEFAULT_WIDTH) * DEFAULT_HEIGHT);
    std::uint32_t* surface = AllocateSurface(chunks);
    if (surface == nullptr) {
        ReleaseSession(*session);
        error.Append("memoire graphique epuisee");
        return false;
    }

    session->descriptor = descriptor;
    session->argument.Assign(argument);
    session->pid = aura::kernel::proc::Pid{};
    const auto slot = static_cast<std::int32_t>(session - g_sessions);
    session->live = new (static_cast<void*>(session->context))
        Context(*descriptor, surface, chunks * CHUNK_PIXELS, DEFAULT_WIDTH, DEFAULT_HEIGHT, slot,
                service::Services().display, session->argument.View(), session->storage);

    aura::kernel::proc::Process* process = aura::kernel::proc::Processes().Start(
        descriptor->id, &AppTrampoline, session->live, aura::kernel::sched::PRIORITY_NORMAL);
    if (process == nullptr) {
        FreeSurface(surface, chunks * CHUNK_PIXELS);
        ReleaseSession(*session);
        error.Append("lancement du processus impossible");
        return false;
    }
    session->pid = process->Id();
    pid = session->pid;
    return true;
}

namespace {

    void ReleaseWithSurface(Session& session) {
        if (session.live != nullptr) {
            FreeSurface(session.live->Surface(), session.live->SurfaceCapacity());
        }
        ReleaseSession(session);
    }

} /* namespace */

void Release(aura::kernel::proc::Pid pid) {
    if (!pid.IsValid()) return;
    for (Session& session : g_sessions) {
        if (session.used.Load(aura::kernel::memory::MemoryOrder::Acquire) && session.pid == pid) {
            ReleaseWithSurface(session);
            return;
        }
    }
}

void ReapSessions() {
    for (Session& session : g_sessions) {
        if (!session.used.Load(aura::kernel::memory::MemoryOrder::Acquire) || !session.pid.IsValid()) {
            continue;
        }
        const aura::kernel::proc::Process* process = aura::kernel::proc::Processes().Find(session.pid);
        if (process == nullptr || process->State() == aura::kernel::proc::ProcessState::Exited ||
            process->State() == aura::kernel::proc::ProcessState::Failed) {
            ReleaseWithSurface(session);
        }
    }
}

const Descriptor* CandidatesFor(aura::kernel::lib::StringView path, const Descriptor*& first,
                                std::size_t& count) {
    const aura::kernel::lib::StringView extension = Extension(path);
    first = nullptr;
    count = 0;
    for (std::size_t index = 0; index < AppCount(); ++index) {
        const Descriptor& descriptor = __user_apps_start[index];
        if (config::ListContains(aura::kernel::lib::StringView{descriptor.extensions}, extension)) {
            if (first == nullptr) first = &descriptor;
            ++count;
        }
    }
    return first;
}

// ============================================================================
// BOUCLE COMMUNE
// ============================================================================

void Run(Context& context, Application& application) {
    application.OnStart();
    std::uint32_t generation = config::Generation();
    std::uint32_t font_generation = aura::gfx::FontGeneration();
    std::uint8_t previous_buttons = 0;
    bool closing = false;
    while (!closing) {
        aura::kernel::proc::Process* process = aura::kernel::proc::Processes().Current();
        if (process == nullptr || process->StopRequested()) break;

        aura::kernel::proc::Message message;
        while (process->Box().TryReceive(message)) {
            switch (message.kind) {
            case aura::kernel::proc::MessageKind::Input:
                if (application.OnEvent(service::DecodeInput(message, previous_buttons))) {
                    context.Damage();
                }
                break;
            case aura::kernel::proc::MessageKind::AppEvent:
                context.Resize(static_cast<std::int32_t>(message.a),
                               static_cast<std::int32_t>(message.b));
                application.OnResize(context.Width(), context.Height());
                context.Damage();
                break;
            case aura::kernel::proc::MessageKind::AppClose:
                closing = true;
                break;
            default:
                application.OnMessage(message);
                break;
            }
        }
        if (closing) break;

        // Un entier compare a chaque tour : aucune lecture de fichier.
        const std::uint32_t latest = config::Generation();
        // La police est appliquee par le compositeur, un peu apres le
        // changement de parametres : sa propre generation declenche une
        // seconde mise en page, faute de quoi l'application garderait une
        // image composee avec l'ancienne police.
        const std::uint32_t latest_font = aura::gfx::FontGeneration();
        if (latest != generation || latest_font != font_generation) {
            generation = latest;
            font_generation = latest_font;
            application.OnSettingsChanged(config::Current());
            context.Damage();
        }

        application.OnTick(static_cast<std::uint64_t>(aura::kernel::sys::UptimeMs().value));

        // Dessiner uniquement sur demande : une application au repos ne doit
        // ni consommer de CPU ni reveiller le compositeur 60 fois par seconde.
        if (context.NeedsRedraw()) {
            context.BeginDraw();
            application.Draw(context.Canvas());
            context.EndDraw();
            context.FlushDamage();
        }
        (void)aura::kernel::sys::Sleep(16);
    }
    context.RequestClose();
}

} /* namespace aura::app */
