#include "runtime/host.hpp"

#include "runtime/shell_state.hpp"

#include "app/application.hpp"
#include "config/settings.hpp"
#include "dev/class.hpp"
#include "gfx/display_layout.hpp"
#include "hal/rtc.hpp"
#include "hal/timer.hpp"
#include "proc/process.hpp"
#include "runtime/input_state.hpp"
#include "sched/task.hpp"
#include "security/sha512.hpp"
#include "service/protocol.hpp"
#include "shell/session.hpp"
#include "supervisor/client.hpp"
#include "sys/abi.hpp"

namespace aura::runtime {

namespace {

    using namespace shell::lang;

    bool MakeText(ValueArena& arena, aura::kernel::lib::StringView text, Value& value) {
        return arena.MakeText(text, value);
    }

    bool MakeList(ValueArena& arena, const Value* items, std::size_t count,
                  Value& value) {
        return arena.MakeList(items, count, value);
    }

    void SetError(aura::kernel::lib::Text& error, aura::kernel::lib::StringView message) {
        error.Clear();
        error.Append(message);
    }

    const char* BusName(std::uint32_t bus) {
        switch (bus) {
        case 0: return "racine";
        case 1: return "virtuel";
        case 2: return "plateforme";
        case 3: return "pci";
        case 4: return "virtio";
        default: return "?";
        }
    }

    const char* StateName(std::uint32_t state) {
        switch (state) {
        case 0: return "libre";
        case 1: return "sondage";
        case 2: return "lie";
        case 3: return "reporte";
        default: return "?";
        }
    }

    const char* ProcessStateName(std::uint32_t state) {
        switch (state) {
        case 0: return "libre";
        case 1: return "demarrage";
        case 2: return "en cours";
        case 3: return "termine";
        case 4: return "echec";
        default: return "?";
        }
    }

    const char* DeviceClassName(std::uint32_t value) {
        switch (static_cast<aura::kernel::dev::DeviceClass>(value)) {
        case aura::kernel::dev::DeviceClass::Generic:             return "generique";
        case aura::kernel::dev::DeviceClass::Block:               return "bloc";
        case aura::kernel::dev::DeviceClass::Stream:              return "flux";
        case aura::kernel::dev::DeviceClass::Network:             return "reseau";
        case aura::kernel::dev::DeviceClass::Display:             return "affichage";
        case aura::kernel::dev::DeviceClass::Input:               return "entree";
        case aura::kernel::dev::DeviceClass::Audio:               return "audio";
        case aura::kernel::dev::DeviceClass::Clock:               return "horloge";
        case aura::kernel::dev::DeviceClass::Bus:                 return "bus";
        case aura::kernel::dev::DeviceClass::Memory:              return "memoire";
        case aura::kernel::dev::DeviceClass::InterruptController: return "interruptions";
        case aura::kernel::dev::DeviceClass::Other:               return "autre";
        }
        return "?";
    }

    const char* TaskClassName(std::uint32_t value) {
        switch (static_cast<aura::kernel::sched::TaskClass>(value)) {
        case aura::kernel::sched::TaskClass::Kernel:  return "noyau";
        case aura::kernel::sched::TaskClass::User:    return "utilisateur";
        case aura::kernel::sched::TaskClass::Service: return "service";
        case aura::kernel::sched::TaskClass::Driver:  return "pilote";
        case aura::kernel::sched::TaskClass::Worker:  return "worker";
        case aura::kernel::sched::TaskClass::Idle:    return "repos";
        case aura::kernel::sched::TaskClass::Other:   return "autre";
        }
        return "?";
    }

    bool QueryDevice(std::size_t index, aura::kernel::sys::DeviceRecord& record) {
        const auto result = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::DeviceList,
            aura::kernel::sys::Args::Of(index,
                                  reinterpret_cast<std::uintptr_t>(&record)));
        return result.IsOk() && result.value == 1;
    }

    bool QueryDriver(std::size_t index, aura::kernel::sys::DriverRecord& record) {
        const auto result = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::DriverList,
            aura::kernel::sys::Args::Of(index,
                                  reinterpret_cast<std::uintptr_t>(&record)));
        return result.IsOk() && result.value == 1;
    }

    bool QueryProcess(std::size_t index, aura::kernel::sys::ProcessRecord& record) {
        const auto result = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::ProcessList,
            aura::kernel::sys::Args::Of(index,
                                  reinterpret_cast<std::uintptr_t>(&record)));
        return result.IsOk() && result.value == 1;
    }

    bool FileStat(const aura::kernel::lib::StringView path, aura::kernel::sys::FileStat& record) {
        return aura::kernel::sys::Invoke(
                   aura::kernel::sys::Number::FileStat,
                   aura::kernel::sys::Args::Of(
                       reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                       reinterpret_cast<std::uintptr_t>(&record)))
            .IsOk();
    }

    bool FileRead(const aura::kernel::lib::StringView path, std::uint64_t offset, void* buffer,
                  std::uint64_t size, std::uint64_t& read) {
        const auto result = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileRead,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                  path.Size(), offset,
                                  reinterpret_cast<std::uintptr_t>(buffer), size));
        if (!result.IsOk()) {
            return false;
        }
        read = static_cast<std::uint64_t>(result.value);
        return true;
    }

    bool FileWrite(const aura::kernel::lib::StringView path, std::uint64_t offset,
                   const void* buffer, std::uint64_t size, bool create) {
        return aura::kernel::sys::Invoke(
                   aura::kernel::sys::Number::FileWrite,
                   aura::kernel::sys::Args::Of(
                       reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                       offset, reinterpret_cast<std::uintptr_t>(buffer), size,
                       create ? 1 : 0))
            .IsOk();
    }

    bool IsDirectory(const aura::kernel::lib::StringView path) {
        aura::kernel::sys::FileStat stat;
        return FileStat(path, stat) && stat.kind == 1;
    }

} /* namespace */

bool RuntimeHost::Argument(const ValueArena& arena, const Value* arguments,
                           std::size_t count, std::size_t index,
                           aura::kernel::lib::StringView& value) const {
    if (index >= count || arguments[index].kind != ValueKind::Text) {
        return false;
    }
    value = arena.Text(arguments[index]);
    return true;
}

bool RuntimeHost::Resolve(aura::kernel::lib::StringView path, aura::kernel::lib::BasicText<256>& absolute) const {
    absolute.Clear();
    aura::kernel::lib::BasicText<512> combined;
    if (!path.Empty() && path[0] == '/') {
        combined.Assign(path);
    } else {
        combined.Assign(m_cwd.View());
        if (!combined.Empty() && combined[combined.Size() - 1] != '/') {
            combined.Append('/');
        }
        combined.Append(path);
    }

    char segments[16][64]{};
    std::size_t lengths[16]{};
    std::size_t segment_count = 0;
    std::size_t index = 0;
    while (index < combined.Size()) {
        while (index < combined.Size() && combined[index] == '/') {
            ++index;
        }
        const std::size_t start = index;
        while (index < combined.Size() && combined[index] != '/') {
            ++index;
        }
        const std::size_t length = index - start;
        if (length == 0) {
            continue;
        }
        if (length == 1 && combined[start] == '.') {
            continue;
        }
        if (length == 2 && combined[start] == '.' && combined[start + 1] == '.') {
            if (segment_count != 0) {
                --segment_count;
            }
            continue;
        }
        if (segment_count >= 16) {
            return false;
        }
        const std::size_t keep = length < 63 ? length : 63;
        for (std::size_t part = 0; part < keep; ++part) {
            segments[segment_count][part] = combined[start + part];
        }
        segments[segment_count][keep] = '\0';
        lengths[segment_count] = keep;
        ++segment_count;
    }

    if (segment_count == 0) {
        absolute.Append('/');
        return true;
    }
    for (std::size_t segment = 0; segment < segment_count; ++segment) {
        absolute.Append('/');
        absolute.Append(aura::kernel::lib::StringView{segments[segment], lengths[segment]});
    }
    return true;
}

// ============================================================================
// AUTORISATION (sudo / polkit)
// ============================================================================

bool RuntimeHost::IsSystemPath(aura::kernel::lib::StringView path) {
    const auto under = [&path](aura::kernel::lib::StringView root) {
        if (path.Size() < root.Size()) return false;
        if (path.Sub(0, root.Size()) != root) return false;
        return path.Size() == root.Size() || path[root.Size()] == '/';
    };
    return under("/etc") || under("/dev");
}

bool RuntimeHost::IsAccountsPath(aura::kernel::lib::StringView path) {
    // `users`, et `users.tmp` pendant une ecriture atomique.
    const aura::kernel::lib::StringView base{security::USERS_PATH};
    return path.Size() >= base.Size() && path.Sub(0, base.Size()) == base;
}

void RuntimeHost::Notice(aura::kernel::lib::StringView text) {
    if (!m_requester.IsValid()) return;
    const aura::kernel::proc::Message message = service::MakeShellResponse(0, text, false, false);
    for (int attempt = 0; attempt < 32; ++attempt) {
        if (aura::kernel::proc::Processes().Send(m_requester, message)) return;
        (void)aura::kernel::sys::Yield();
    }
}

RuntimeHost::SecretResult RuntimeHost::AskSecret(aura::kernel::lib::StringView prompt,
                                                 aura::kernel::lib::BasicText<128>& secret) {
    secret.Clear();
    aura::kernel::proc::Process* self = aura::kernel::proc::Processes().Current();
    if (self == nullptr || !m_requester.IsValid() || !m_interactive) return SecretResult::Unavailable;
    bool sent = false;
    for (int attempt = 0; attempt < 32 && !sent; ++attempt) {
        sent = aura::kernel::proc::Processes().Send(m_requester, service::MakeSecretPrompt(prompt));
        if (!sent) (void)aura::kernel::sys::Yield();
    }
    if (!sent) return SecretResult::Unavailable;

    const std::uint64_t start = HAL::Timer::UptimeMs();
    while (HAL::Timer::UptimeMs() - start < SECRET_TIMEOUT_MS) {
        if (self->StopRequested()) return SecretResult::Unavailable;
        // Le terminal a pu etre ferme : inutile d'attendre une minute.
        if (aura::kernel::proc::Processes().Find(m_requester) == nullptr) return SecretResult::Unavailable;
        aura::kernel::proc::Message message;
        if (!self->Box().TryReceive(message)) {
            (void)aura::kernel::sys::Sleep(10);
            continue;
        }
        if (message.kind != aura::kernel::proc::MessageKind::Command) continue;
        const bool is_secret = (message.b & service::SHELL_SECRET) != 0;
        if (is_secret && message.sender == m_requester) {
            const bool cancelled = (message.b & service::SHELL_CANCELLED) != 0;
            if (!cancelled) secret.Assign(aura::kernel::lib::StringView{message.text});
            security::SecureZero(message.text, sizeof(message.text));
            return cancelled ? SecretResult::Cancelled : SecretResult::Ok;
        }
        if (is_secret) {
            // Saisie d'un autre terminal : jamais executee, toujours effacee.
            security::SecureZero(message.text, sizeof(message.text));
            continue;
        }
        // Autre commande pendant l'attente : refusee tout de suite plutot
        // que perdue (son terminal resterait bloque).
        if (message.sender.IsValid()) {
            (void)aura::kernel::proc::Processes().Send(
                message.sender,
                service::MakeShellResponse(
                    0, "shell occupe : authentification en cours dans un autre terminal\n", true,
                    false));
        }
    }
    return SecretResult::Timeout;
}

bool RuntimeHost::Authorize(security::Permission permission, aura::kernel::lib::StringView action,
                            aura::kernel::lib::Text& error) {
    security::AccountInfo user;
    if (!security::CurrentUser(user)) {
        error.Assign(action);
        error.Append(" : aucune session ouverte, action refusee");
        return false;
    }
    // Une autorisation ne vaut que pour l'utilisateur qui l'a obtenue.
    if (aura::kernel::lib::StringView{m_grant_user} != aura::kernel::lib::StringView{user.name}) {
        security::RevokeGrant(m_grant);
        m_grant_user[0] = '\0';
    }
    if (security::GrantAllows(m_grant, permission)) return true;
    if (!m_interactive || !m_requester.IsValid()) {
        error.Assign(action);
        error.Append(" exige une authentification : appel non interactif refuse "
                     "(lancez-la depuis le Terminal)");
        return false;
    }

    // Comme sudo : l'utilisateur qui a le droit confirme avec son propre mot
    // de passe. Sinon, comme polkit : celui d'un compte qui a le droit.
    const bool self = security::SessionAllows(permission);
    for (std::size_t attempt = 1; attempt <= AUTH_ATTEMPTS; ++attempt) {
        aura::kernel::lib::BasicText<220> prompt;
        prompt.Append("[auth] ");
        prompt.Append(action);
        if (self) {
            prompt.Append(" : mot de passe de ");
            prompt.Append(aura::kernel::lib::StringView{user.name});
        } else {
            prompt.Append(" exige un administrateur : mot de passe d'un compte autorise");
        }
        prompt.Append(" (Echap annule)\n");
        aura::kernel::lib::BasicText<128> secret;
        const SecretResult asked = AskSecret(prompt.View(), secret);
        if (asked != SecretResult::Ok) {
            security::SecureZero(secret.Data(), aura::kernel::lib::BasicText<128>::CAPACITY);
            error.Assign(asked == SecretResult::Cancelled ? "authentification annulee"
                         : asked == SecretResult::Timeout ? "authentification : delai de 60 s depasse"
                                                           : "authentification : terminal indisponible");
            return false;
        }
        security::Grant grant;
        const security::Status status = security::Elevate(
            permission, self ? aura::kernel::lib::StringView{user.name} : aura::kernel::lib::StringView{}, secret.View(), grant);
        security::SecureZero(secret.Data(), aura::kernel::lib::BasicText<128>::CAPACITY);
        if (status == security::Status::Ok) {
            m_grant = grant;
            config::Assign(m_grant_user, aura::kernel::lib::StringView{user.name});
            Notice("[auth] autorise pour 5 minutes (user.revoke() pour oublier)\n");
            return true;
        }
        if (status != security::Status::AuthFailed) {
            // Temporisation, droit manquant : reessayer ne changerait rien.
            error.Assign(security::Describe(status));
            return false;
        }
        aura::kernel::lib::BasicText<128> notice;
        notice.Append(security::Describe(status));
        notice.Append(" (essai ");
        notice.AppendUnsigned(attempt);
        notice.Append(" sur ");
        notice.AppendUnsigned(AUTH_ATTEMPTS);
        notice.Append(")\n");
        Notice(notice.View());
    }
    error.Assign("trois echecs d'authentification : action refusee");
    return false;
}

bool RuntimeHost::Call(NativeNamespace ns, aura::kernel::lib::StringView method,
                       const Value* arguments, std::size_t count, ValueArena& arena,
                       Value& result, aura::kernel::lib::Text& error) {
    switch (ns) {
    case NativeNamespace::System:
        return System(method, arguments, count, arena, result, error);
    case NativeNamespace::Memory:
        return Memory(method, arguments, count, arena, result, error);
    case NativeNamespace::File:
        return File(method, arguments, count, arena, result, error);
    case NativeNamespace::Directory:
        return Directory(method, arguments, count, arena, result, error);
    case NativeNamespace::Device:
        return Device(method, arguments, count, arena, result, error);
    case NativeNamespace::Driver:
        return Driver(method, arguments, count, arena, result, error);
    case NativeNamespace::Disk:
        return Disk(method, arguments, count, arena, result, error);
    case NativeNamespace::Task:
        return Task(method, arguments, count, arena, result, error);
    case NativeNamespace::User:
        return User(method, arguments, count, arena, result, error);
    case NativeNamespace::Shell:
        return Shell(method, arguments, count, arena, result, error);
    case NativeNamespace::Mouse:
        return Mouse(method, arguments, count, arena, result, error);
    case NativeNamespace::Date:
        return Date(method, arguments, count, arena, result, error);
    case NativeNamespace::Service:
        return Service(method, arguments, count, arena, result, error);
    case NativeNamespace::App:
        return App(method, arguments, count, arena, result, error);
    case NativeNamespace::Display:
        return Display(method, arguments, count, arena, result, error);
    case NativeNamespace::History:
        return History(method, arguments, count, arena, result, error);
    case NativeNamespace::None:
        break;
    }
    SetError(error, "namespace inconnu");
    return false;
}

// ============================================================================
// SYSTEME ET MEMOIRE
// ============================================================================

bool RuntimeHost::System(const aura::kernel::lib::StringView& method, const Value* arguments,
                         std::size_t count, ValueArena& arena, Value& result,
                         aura::kernel::lib::Text& error) {
    if (method == aura::kernel::lib::StringView{"info"}) {
        aura::kernel::sys::MemoryInfo memory;
        const auto uptime = aura::kernel::sys::UptimeMs();
        const auto memory_result = aura::kernel::sys::Memory(memory);
        const auto pid = aura::kernel::sys::Invoke(aura::kernel::sys::Number::ProcessSelf,
                                             aura::kernel::sys::Args{});
        aura::kernel::lib::Text text;
        text.Append("AuraOS - noyau bare-metal\n");
        text.Append("uptime     : ");
        text.AppendUnsigned(uptime.IsOk() ? static_cast<std::uint64_t>(uptime.value) / 1000u
                                          : 0);
        text.Append(" s\n");
        text.Append("pid session: ");
        text.AppendUnsigned(pid.IsOk() ? static_cast<std::uint64_t>(pid.value) : 0);
        text.Append('\n');
        if (memory_result.IsOk()) {
            text.Append("memoire    : ");
            text.AppendUnsigned(memory.free_pages * 4096 / (1024 * 1024));
            text.Append(" Mio libres / ");
            text.AppendUnsigned(memory.total_pages * 4096 / (1024 * 1024));
            text.Append(" Mio\n");
        }
        text.Append("interface  : compositeur Aura, shell objets\n");
        return MakeText(arena, text.View(), result);
    }
    if (method == aura::kernel::lib::StringView{"uptime"}) {
        const auto uptime = aura::kernel::sys::UptimeMs();
        result = Value::Int(uptime.IsOk() ? uptime.value : 0);
        return true;
    }
    if (method == aura::kernel::lib::StringView{"sleep"}) {
        if (count == 0 || arguments[0].kind != ValueKind::Int || arguments[0].number < 0) {
            SetError(error, "sleep attend une duree en millisecondes");
            return false;
        }
        const auto slept = aura::kernel::sys::Sleep(static_cast<std::uint64_t>(arguments[0].number));
        if (!slept.IsOk()) {
            SetError(error, aura::kernel::sys::Describe(slept.error));
            return false;
        }
        result = Value::Nil();
        return true;
    }
    if (method == aura::kernel::lib::StringView{"cpu"}) {
        aura::kernel::sys::CpuStats stats;
        const auto status = aura::kernel::sys::CpuInformation(stats);
        if (!status.IsOk()) {
            SetError(error, aura::kernel::sys::Describe(status.error));
            return false;
        }
        aura::kernel::lib::Text text;
        text.Append("coeurs   : ");
        text.AppendUnsigned(stats.online);
        text.Append('/');
        text.AppendUnsigned(stats.count);
        text.Append(" en ligne\n");
        for (std::uint32_t index = 0;
             index < stats.count && index < aura::kernel::sys::MAX_CPU_RECORDS; ++index) {
            text.Append("coeur ");
            text.AppendUnsigned(index);
            text.Append(" : ");
            text.AppendUnsigned(stats.interrupts[index]);
            text.Append(" interruptions, ");
            text.AppendUnsigned(stats.switches[index]);
            text.Append(" commutations, ");
            text.AppendUnsigned(stats.idle_ticks[index]);
            text.Append(" ticks de repos\n");
        }
        return MakeText(arena, text.View(), result);
    }
    if (method == aura::kernel::lib::StringView{"poweroff"}) {
        if (!Authorize(security::Permission::PowerControl, "system.poweroff", error)) return false;
        const auto status = aura::kernel::sys::Invoke(aura::kernel::sys::Number::Shutdown,
                                                aura::kernel::sys::Args{});
        if (status.IsOk()) {
            // Une extinction reussie ne revient pas ; si le firmware a rendu la
            // main, c'est qu'il n'a pas applique la demande.
            result = Value::Nil();
            return true;
        }
        SetError(error, aura::kernel::sys::Describe(status.error));
        return false;
    }
    if (method == aura::kernel::lib::StringView{"reboot"}) {
        if (!Authorize(security::Permission::PowerControl, "system.reboot", error)) return false;
        const auto status = aura::kernel::sys::Invoke(aura::kernel::sys::Number::Restart,
                                                aura::kernel::sys::Args{});
        if (status.IsOk()) {
            result = Value::Nil();
            return true;
        }
        SetError(error, aura::kernel::sys::Describe(status.error));
        return false;
    }
    SetError(error, "methode system inconnue");
    return false;
}

bool RuntimeHost::Memory(const aura::kernel::lib::StringView& method, const Value* arguments,
                         std::size_t count, ValueArena& arena, Value& result,
                         aura::kernel::lib::Text& error) {
    (void)arguments;
    (void)count;
    if (method != aura::kernel::lib::StringView{"info"}) {
        SetError(error, "methode memory inconnue");
        return false;
    }
    aura::kernel::sys::MemoryInfo memory;
    const auto status = aura::kernel::sys::Memory(memory);
    if (!status.IsOk()) {
        SetError(error, aura::kernel::sys::Describe(status.error));
        return false;
    }
    aura::kernel::lib::Text text;
    text.Append("pages totales : ");
    text.AppendUnsigned(memory.total_pages);
    text.Append("\npages libres  : ");
    text.AppendUnsigned(memory.free_pages);
    text.Append("\nlibre         : ");
    text.AppendUnsigned(memory.free_pages * 4096 / (1024 * 1024));
    text.Append(" Mio");
    return MakeText(arena, text.View(), result);
}

// ============================================================================
// FICHIERS ET REPERTOIRES
// ============================================================================

bool RuntimeHost::File(const aura::kernel::lib::StringView& method, const Value* arguments,
                       std::size_t count, ValueArena& arena, Value& result,
                       aura::kernel::lib::Text& error) {
    aura::kernel::lib::StringView path;
    if (!Argument(arena, arguments, count, 0, path)) {
        SetError(error, "chemin attendu");
        return false;
    }
    aura::kernel::lib::BasicText<256> resolved;
    if (!Resolve(path, resolved)) {
        SetError(error, "chemin trop profond");
        return false;
    }
    // Ecrire sous /etc ou /dev, ou lire la base des comptes (empreintes),
    // exige le droit SystemFiles.
    const bool writes = method == aura::kernel::lib::StringView{"write"} || method == aura::kernel::lib::StringView{"create"} ||
                        method == aura::kernel::lib::StringView{"remove"};
    if ((writes && IsSystemPath(resolved.View())) ||
        (IsAccountsPath(resolved.View()) && method == aura::kernel::lib::StringView{"read"})) {
        aura::kernel::lib::BasicText<300> action;
        action.Append("file.");
        action.Append(method);
        action.Append(' ');
        action.Append(resolved.View());
        if (!Authorize(security::Permission::SystemFiles, action.View(), error)) return false;
    }

    if (method == aura::kernel::lib::StringView{"read"}) {
        aura::kernel::sys::FileStat stat;
        if (!FileStat(resolved.View(), stat)) {
            SetError(error, "fichier introuvable");
            return false;
        }
        std::uint64_t offset = 0;
        std::uint64_t limit = stat.size < sizeof(m_io) ? stat.size : sizeof(m_io);
        if (count > 1 && arguments[1].kind == ValueKind::Int &&
            arguments[1].number >= 0) {
            offset = static_cast<std::uint64_t>(arguments[1].number);
            if (offset >= stat.size) {
                limit = 0;
            } else if (limit > stat.size - offset) {
                limit = stat.size - offset;
            }
        }
        if (count > 2 && arguments[2].kind == ValueKind::Int &&
            arguments[2].number >= 0) {
            const auto requested = static_cast<std::uint64_t>(arguments[2].number);
            if (requested < limit) {
                limit = requested;
            }
        }
        std::uint64_t read = 0;
        if (!FileRead(resolved.View(), offset, m_io, limit, read)) {
            SetError(error, "lecture impossible");
            return false;
        }
        return MakeText(arena, aura::kernel::lib::StringView{m_io, static_cast<std::size_t>(read)},
                        result);
    }

    if (method == aura::kernel::lib::StringView{"write"} || method == aura::kernel::lib::StringView{"create"}) {
        aura::kernel::lib::StringView content;
        if (method == aura::kernel::lib::StringView{"write"} && !Argument(arena, arguments, count, 1, content)) {
            SetError(error, "contenu attendu");
            return false;
        }
        if (method == aura::kernel::lib::StringView{"create"} && count > 1) {
            (void)Argument(arena, arguments, count, 1, content);
        }
        std::uint64_t offset = 0;
        if (count > 2 && arguments[2].kind == ValueKind::Text &&
            arena.Text(arguments[2]) == aura::kernel::lib::StringView{"append"}) {
            aura::kernel::sys::FileStat stat;
            if (FileStat(resolved.View(), stat)) {
                offset = stat.size;
            }
        }
        if (!FileWrite(resolved.View(), offset, content.Data(), content.Size(), true)) {
            SetError(error, "ecriture impossible");
            return false;
        }
        result = Value::Bool(true);
        return true;
    }

    if (method == aura::kernel::lib::StringView{"info"}) {
        aura::kernel::sys::FileStat stat;
        if (!FileStat(resolved.View(), stat)) {
            SetError(error, "fichier introuvable");
            return false;
        }
        aura::kernel::lib::Text text;
        text.Append(resolved.View());
        text.Append("\ntaille : ");
        text.AppendUnsigned(stat.size);
        text.Append(" octets\nliens  : ");
        text.AppendUnsigned(stat.links);
        text.Append("\ntype   : ");
        text.Append(stat.kind == 1 ? "repertoire" : "fichier");
        return MakeText(arena, text.View(), result);
    }

    if (method == aura::kernel::lib::StringView{"size"}) {
        aura::kernel::sys::FileStat stat;
        if (!FileStat(resolved.View(), stat)) {
            SetError(error, "fichier introuvable");
            return false;
        }
        result = Value::Int(static_cast<std::int64_t>(stat.size));
        return true;
    }

    if (method == aura::kernel::lib::StringView{"exists"}) {
        aura::kernel::sys::FileStat stat;
        result = Value::Bool(FileStat(resolved.View(), stat));
        return true;
    }

    if (method == aura::kernel::lib::StringView{"remove"}) {
        const auto status = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::FileRemove,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(resolved.CStr()),
                                  resolved.Size()));
        result = Value::Bool(status.IsOk());
        return true;
    }

    SetError(error, "methode file inconnue");
    return false;
}

bool RuntimeHost::Directory(const aura::kernel::lib::StringView& method, const Value* arguments,
                            std::size_t count, ValueArena& arena, Value& result,
                            aura::kernel::lib::Text& error) {
    aura::kernel::lib::StringView path;
    if (count != 0 && !Argument(arena, arguments, count, 0, path)) {
        path = aura::kernel::lib::StringView{"."};
    }
    aura::kernel::lib::BasicText<256> resolved;
    if (!Resolve(path.Empty() ? aura::kernel::lib::StringView{"."} : path, resolved)) {
        SetError(error, "chemin trop profond");
        return false;
    }

    if (method == aura::kernel::lib::StringView{"create"}) {
        if (IsSystemPath(resolved.View())) {
            aura::kernel::lib::BasicText<300> action;
            action.Append("directory.create ");
            action.Append(resolved.View());
            if (!Authorize(security::Permission::SystemFiles, action.View(), error)) return false;
        }
        const auto status = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::DirectoryCreate,
            aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(resolved.CStr()),
                                  resolved.Size()));
        result = Value::Bool(status.IsOk());
        return true;
    }

    if (method == aura::kernel::lib::StringView{"list"}) {
        Value items[24]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; item_count < 24; ++index) {
            aura::kernel::sys::DirectoryRecord record;
            const auto status = aura::kernel::sys::Invoke(
                aura::kernel::sys::Number::DirectoryList,
                aura::kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(resolved.CStr()), resolved.Size(),
                    index, reinterpret_cast<std::uintptr_t>(&record)));
            if (!status.IsOk() || status.value == 0) {
                break;
            }
            if (!MakeText(arena, aura::kernel::lib::StringView{record.name}, items[item_count])) {
                SetError(error, "arena pleine");
                return false;
            }
            ++item_count;
        }
        return MakeList(arena, items, item_count, result);
    }

    if (method == aura::kernel::lib::StringView{"info"}) {
        std::size_t entries = 0;
        for (std::size_t index = 0;; ++index) {
            aura::kernel::sys::DirectoryRecord record;
            const auto status = aura::kernel::sys::Invoke(
                aura::kernel::sys::Number::DirectoryList,
                aura::kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(resolved.CStr()), resolved.Size(),
                    index, reinterpret_cast<std::uintptr_t>(&record)));
            if (!status.IsOk() || status.value == 0) {
                break;
            }
            ++entries;
        }
        aura::kernel::lib::Text text;
        text.Append("repertoire : ");
        text.Append(resolved.View());
        text.Append("\nentrees    : ");
        text.AppendUnsigned(entries);
        return MakeText(arena, text.View(), result);
    }

    if (method == aura::kernel::lib::StringView{"exists"}) {
        result = Value::Bool(IsDirectory(resolved.View()));
        return true;
    }

    SetError(error, "methode directory inconnue");
    return false;
}

// ============================================================================
// PERIPHERIQUES
// ============================================================================

bool RuntimeHost::Device(const aura::kernel::lib::StringView& method, const Value* arguments,
                         std::size_t count, ValueArena& arena, Value& result,
                         aura::kernel::lib::Text& error) {
    if (method == aura::kernel::lib::StringView{"list"}) {
        Value items[24]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; item_count < 24; ++index) {
            aura::kernel::sys::DeviceRecord record;
            if (!QueryDevice(index, record)) {
                break;
            }
            aura::kernel::lib::BasicText<128> line;
            line.Append(record.name);
            line.Append(" [");
            line.Append(BusName(record.bus));
            line.Append(", ");
            line.Append(DeviceClassName(record.device_class));
            line.Append(", ");
            line.Append(StateName(record.state));
            line.Append(']');
            if (!MakeText(arena, line.View(), items[item_count])) {
                SetError(error, "arena pleine");
                return false;
            }
            ++item_count;
        }
        return MakeList(arena, items, item_count, result);
    }

    if (method == aura::kernel::lib::StringView{"count"}) {
        std::size_t total = 0;
        aura::kernel::sys::DeviceRecord record;
        while (QueryDevice(total, record)) {
            ++total;
        }
        result = Value::Int(static_cast<std::int64_t>(total));
        return true;
    }

    if (method == aura::kernel::lib::StringView{"info"} || method == aura::kernel::lib::StringView{"get_id"} ||
        method == aura::kernel::lib::StringView{"get_name"}) {
        aura::kernel::lib::StringView requested;
        bool numeric = false;
        std::int64_t id = 0;
        if (count != 0) {
            if (arguments[0].kind == ValueKind::Int) {
                numeric = true;
                id = arguments[0].number;
            } else if (!Argument(arena, arguments, count, 0, requested)) {
                SetError(error, "identifiant ou nom de peripherique attendu");
                return false;
            }
        }
        aura::kernel::sys::DeviceRecord record;
        for (std::size_t index = 0;; ++index) {
            if (!QueryDevice(index, record)) {
                SetError(error, "peripherique introuvable");
                return false;
            }
            if ((numeric && static_cast<std::int64_t>(index) == id) ||
                (!numeric && aura::kernel::lib::StringView{record.name} == requested)) {
                break;
            }
        }
        if (method == aura::kernel::lib::StringView{"get_name"}) {
            return MakeText(arena, aura::kernel::lib::StringView{record.name}, result);
        }
        if (method == aura::kernel::lib::StringView{"get_id"}) {
            for (std::size_t index = 0;; ++index) {
                aura::kernel::sys::DeviceRecord candidate;
                if (!QueryDevice(index, candidate)) break;
                if (aura::kernel::lib::StringView{candidate.name} == aura::kernel::lib::StringView{record.name}) {
                    result = Value::Int(static_cast<std::int64_t>(index));
                    return true;
                }
            }
            result = Value::Int(-1);
            return true;
        }
        aura::kernel::lib::Text text;
        text.Append(record.name);
        text.Append("\ncompatible : ");
        text.Append(record.compatible[0] != '\0' ? record.compatible : "(aucun)");
        text.Append("\nbus        : ");
        text.Append(BusName(record.bus));
        text.Append("\nclasse     : ");
        text.Append(DeviceClassName(record.device_class));
        text.Append("\netat       : ");
        text.Append(StateName(record.state));
        text.Append("\nressources : ");
        text.AppendUnsigned(record.resources);
        if (record.vendor != 0) {
            text.Append("\npci        : ");
            text.AppendHex(record.vendor, 4);
            text.Append(':');
            text.AppendHex(record.device, 4);
        }
        return MakeText(arena, text.View(), result);
    }

    SetError(error, "methode device inconnue");
    return false;
}

bool RuntimeHost::Driver(const aura::kernel::lib::StringView& method, const Value* arguments,
                         std::size_t count, ValueArena& arena, Value& result,
                         aura::kernel::lib::Text& error) {
    (void)arguments;
    (void)count;
    if (method == aura::kernel::lib::StringView{"list"}) {
        Value items[24]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; item_count < 24; ++index) {
            aura::kernel::sys::DriverRecord record;
            if (!QueryDriver(index, record)) break;
            if (!MakeText(arena, aura::kernel::lib::StringView{record.name}, items[item_count])) {
                SetError(error, "arena pleine");
                return false;
            }
            ++item_count;
        }
        return MakeList(arena, items, item_count, result);
    }
    if (method == aura::kernel::lib::StringView{"count"}) {
        std::size_t total = 0;
        aura::kernel::sys::DriverRecord record;
        while (QueryDriver(total, record)) ++total;
        result = Value::Int(static_cast<std::int64_t>(total));
        return true;
    }
    SetError(error, "methode driver inconnue");
    return false;
}

bool RuntimeHost::Disk(const aura::kernel::lib::StringView& method, const Value* arguments,
                       std::size_t count, ValueArena& arena, Value& result,
                       aura::kernel::lib::Text& error) {
    if (method == aura::kernel::lib::StringView{"list"}) {
        Value items[24]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; item_count < 24; ++index) {
            aura::kernel::sys::DeviceRecord record;
            if (!QueryDevice(index, record)) break;
            if (record.device_class !=
                static_cast<std::uint32_t>(aura::kernel::dev::DeviceClass::Block)) {
                continue;
            }
            aura::kernel::lib::BasicText<128> line;
            line.Append(record.name);
            line.Append(" [");
            line.Append(StateName(record.state));
            line.Append(']');
            if (!MakeText(arena, line.View(), items[item_count])) {
                SetError(error, "arena pleine");
                return false;
            }
            ++item_count;
        }
        return MakeList(arena, items, item_count, result);
    }
    if (method == aura::kernel::lib::StringView{"info"} || method == aura::kernel::lib::StringView{"get_name"}) {
        aura::kernel::lib::StringView requested;
        if (!Argument(arena, arguments, count, 0, requested)) {
            requested = aura::kernel::lib::StringView{"virtio"};
        }
        for (std::size_t index = 0;; ++index) {
            aura::kernel::sys::DeviceRecord record;
            if (!QueryDevice(index, record)) {
                SetError(error, "disque introuvable");
                return false;
            }
            if (record.device_class ==
                    static_cast<std::uint32_t>(aura::kernel::dev::DeviceClass::Block) &&
                (aura::kernel::lib::StringView{record.name}.StartsWith(requested) ||
                 aura::kernel::lib::StringView{record.compatible}.StartsWith(requested))) {
                aura::kernel::lib::Text text;
                text.Append(record.name);
                text.Append("\nbus : ");
                text.Append(BusName(record.bus));
                text.Append("\netat : ");
                text.Append(StateName(record.state));
                return MakeText(arena, text.View(), result);
            }
        }
    }
    SetError(error, "methode disk inconnue");
    return false;
}

bool RuntimeHost::Task(const aura::kernel::lib::StringView& method, const Value* arguments,
                       std::size_t count, ValueArena& arena, Value& result,
                       aura::kernel::lib::Text& error) {
    if (method == aura::kernel::lib::StringView{"list"}) {
        Value items[24]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; item_count < 24; ++index) {
            aura::kernel::sys::ProcessRecord record;
            if (!QueryProcess(index, record)) break;
            aura::kernel::lib::BasicText<128> line;
            line.AppendUnsigned(record.pid);
            line.Append("  ");
            line.Append(record.name);
            line.Append("  [");
            line.Append(ProcessStateName(record.state));
            line.Append(", ");
            line.Append(TaskClassName(record.task_class));
            line.Append(']');
            if (!MakeText(arena, line.View(), items[item_count])) {
                SetError(error, "arena pleine");
                return false;
            }
            ++item_count;
        }
        return MakeList(arena, items, item_count, result);
    }
    if (method == aura::kernel::lib::StringView{"count"}) {
        std::size_t total = 0;
        aura::kernel::sys::ProcessRecord record;
        while (QueryProcess(total, record)) ++total;
        result = Value::Int(static_cast<std::int64_t>(total));
        return true;
    }
    if (method == aura::kernel::lib::StringView{"info"}) {
        std::uint32_t pid = 0;
        aura::kernel::lib::StringView name;
        bool by_name = false;
        if (count != 0) {
            if (arguments[0].kind == ValueKind::Int) {
                pid = static_cast<std::uint32_t>(arguments[0].number);
            } else if (Argument(arena, arguments, count, 0, name)) {
                by_name = true;
            }
        }
        for (std::size_t index = 0;; ++index) {
            aura::kernel::sys::ProcessRecord record;
            if (!QueryProcess(index, record)) {
                SetError(error, "tache introuvable");
                return false;
            }
            if ((by_name && aura::kernel::lib::StringView{record.name} == name) ||
                (!by_name && record.pid == pid)) {
                aura::kernel::lib::Text text;
                text.Append("pid     : ");
                text.AppendUnsigned(record.pid);
                text.Append("\nnom     : ");
                text.Append(record.name);
                text.Append("\netat    : ");
                text.Append(ProcessStateName(record.state));
                text.Append("\nclasse  : ");
                text.Append(TaskClassName(record.task_class));
                text.Append("\nboite   : ");
                text.AppendUnsigned(record.mailbox);
                return MakeText(arena, text.View(), result);
            }
        }
    }
    if (method == aura::kernel::lib::StringView{"kill"}) {
        if (count == 0) {
            SetError(error, "task.kill attend un pid");
            return false;
        }
        if (!Authorize(security::Permission::ManageProcesses, "task.kill", error)) return false;
        std::uint32_t pid = 0;
        if (arguments[0].kind == ValueKind::Int) {
            pid = static_cast<std::uint32_t>(arguments[0].number);
        } else {
            aura::kernel::lib::StringView name;
            if (!Argument(arena, arguments, count, 0, name)) {
                SetError(error, "pid ou nom attendu");
                return false;
            }
            for (std::size_t index = 0;; ++index) {
                aura::kernel::sys::ProcessRecord record;
                if (!QueryProcess(index, record)) {
                    SetError(error, "tache introuvable");
                    return false;
                }
                if (aura::kernel::lib::StringView{record.name} == name) {
                    pid = record.pid;
                    break;
                }
            }
        }
        const auto status = aura::kernel::sys::Invoke(
            aura::kernel::sys::Number::ProcessStop, aura::kernel::sys::Args::Of(pid));
        result = Value::Bool(status.IsOk());
        return true;
    }
    SetError(error, "methode task inconnue");
    return false;
}

bool RuntimeHost::User(const aura::kernel::lib::StringView& method, const Value* arguments,
                       std::size_t count, ValueArena& arena, Value& result,
                       aura::kernel::lib::Text& error) {
    const auto status_error = [&error](security::Status status) {
        SetError(error, aura::kernel::lib::StringView{security::Describe(status)});
        return false;
    };
    const auto privileged = [](security::Role role) {
        return role == security::Role::Admin || role == security::Role::CoAdmin;
    };
    security::AccountInfo current;
    const bool has_session = security::CurrentUser(current);

    if (method == aura::kernel::lib::StringView{"list"} || method == aura::kernel::lib::StringView{"list_name"}) {
        Value items[security::MAX_ACCOUNTS];
        std::size_t total = 0;
        security::AccountInfo account;
        for (std::size_t index = 0; index < security::MAX_ACCOUNTS; ++index) {
            if (!security::AccountAt(index, account)) break;
            if (!MakeText(arena, aura::kernel::lib::StringView{account.name}, items[total])) {
                SetError(error, "arena pleine");
                return false;
            }
            ++total;
        }
        return MakeList(arena, items, total, result);
    }
    if (method == aura::kernel::lib::StringView{"get_name"} || method == aura::kernel::lib::StringView{"whoami"}) {
        return MakeText(arena, has_session ? aura::kernel::lib::StringView{current.name} : aura::kernel::lib::StringView{},
                        result);
    }
    if (method == aura::kernel::lib::StringView{"get_id"}) {
        std::int64_t id = -1;
        security::AccountInfo account;
        for (std::size_t index = 0; has_session && index < security::MAX_ACCOUNTS; ++index) {
            if (!security::AccountAt(index, account)) break;
            if (aura::kernel::lib::StringView{account.name} == aura::kernel::lib::StringView{current.name}) {
                id = static_cast<std::int64_t>(index);
            }
        }
        result = Value::Int(id);
        return true;
    }
    if (method == aura::kernel::lib::StringView{"info"}) {
        aura::kernel::lib::StringView name = has_session ? aura::kernel::lib::StringView{current.name} : aura::kernel::lib::StringView{};
        if (count != 0 && !Argument(arena, arguments, count, 0, name)) {
            SetError(error, "user.info attend un identifiant");
            return false;
        }
        security::AccountInfo account;
        if (name.Empty() || !security::FindAccount(name, account)) {
            return status_error(security::Status::NotFound);
        }
        aura::kernel::lib::BasicText<256> text;
        text.Append("utilisateur : ");
        text.Append(aura::kernel::lib::StringView{account.name});
        text.Append("\nnom affiche : ");
        text.Append(aura::kernel::lib::StringView{account.display});
        text.Append("\nrole : ");
        text.Append(security::RoleLabel(account.role));
        text.Append(" (");
        text.Append(security::RoleId(account.role));
        text.Append(")\navatar : ");
        text.Append(aura::kernel::lib::StringView{account.avatar});
        text.Append("\nsession : ");
        text.Append(has_session && aura::kernel::lib::StringView{current.name} == aura::kernel::lib::StringView{account.name}
                        ? "ouverte\n"
                        : "non\n");
        return MakeText(arena, text.View(), result);
    }
    if (method == aura::kernel::lib::StringView{"revoke"}) {
        security::RevokeGrant(m_grant);
        m_grant_user[0] = '\0';
        return MakeText(arena, "autorisation oubliee : la prochaine action protegee redemandera "
                               "un mot de passe",
                        result);
    }

    // --- Modifications ---

    if (method == aura::kernel::lib::StringView{"passwd"}) {
        aura::kernel::lib::StringView name = has_session ? aura::kernel::lib::StringView{current.name} : aura::kernel::lib::StringView{};
        if (count != 0 && !Argument(arena, arguments, count, 0, name)) {
            SetError(error, "user.passwd attend un identifiant");
            return false;
        }
        if (!has_session) return status_error(security::Status::NoSession);
        const bool own = name == aura::kernel::lib::StringView{current.name};
        security::AccountInfo target;
        if (!own) {
            if (!security::FindAccount(name, target)) return status_error(security::Status::NotFound);
            if (!Authorize(privileged(target.role) ? security::Permission::ManageAdmins
                                                   : security::Permission::ManageUsers,
                           "user.passwd", error)) {
                return false;
            }
        }
        // Mot de passe actuel (le sien), puis nouveau et confirmation.
        aura::kernel::lib::BasicText<128> secrets[3];
        const char* prompts[3] = {"Mot de passe actuel :\n", "Nouveau mot de passe :\n",
                                  "Confirmez le nouveau mot de passe :\n"};
        const std::size_t first = own ? 0 : 1;
        SecretResult asked = SecretResult::Ok;
        for (std::size_t index = first; index < 3 && asked == SecretResult::Ok; ++index) {
            asked = AskSecret(aura::kernel::lib::StringView{prompts[index]}, secrets[index]);
        }
        security::Status status = security::Status::InvalidPassword;
        if (asked == SecretResult::Ok) {
            status = own ? security::ChangeOwnPassword(secrets[0].View(), secrets[1].View(),
                                                       secrets[2].View())
                         : security::ResetPassword(m_grant, name, secrets[1].View(),
                                                   secrets[2].View());
        }
        for (aura::kernel::lib::BasicText<128>& secret : secrets) {
            security::SecureZero(secret.Data(), aura::kernel::lib::BasicText<128>::CAPACITY);
        }
        if (asked != SecretResult::Ok) {
            SetError(error, asked == SecretResult::Cancelled ? "saisie annulee"
                                                              : "saisie impossible (terminal requis)");
            return false;
        }
        if (status != security::Status::Ok) return status_error(status);
        return MakeText(arena, "mot de passe modifie", result);
    }

    if (method == aura::kernel::lib::StringView{"add"}) {
        aura::kernel::lib::StringView name;
        aura::kernel::lib::StringView display;
        aura::kernel::lib::StringView role_text{"standard"};
        if (!Argument(arena, arguments, count, 0, name) ||
            !Argument(arena, arguments, count, 1, display)) {
            SetError(error, "user.add attend identifiant, nom affiche [, role]");
            return false;
        }
        if (count > 2 && !Argument(arena, arguments, count, 2, role_text)) {
            SetError(error, "role attendu : admin, coadmin, standard, limited");
            return false;
        }
        security::Role role = security::Role::Standard;
        if (!security::ParseRole(role_text, role)) {
            SetError(error, "role inconnu : admin, coadmin, standard, limited");
            return false;
        }
        // Validation avant toute demande de mot de passe.
        if (!security::IsValidName(name)) return status_error(security::Status::InvalidName);
        if (!security::IsValidDisplayName(display)) {
            return status_error(security::Status::InvalidDisplayName);
        }
        if (!Authorize(privileged(role) ? security::Permission::ManageAdmins
                                        : security::Permission::ManageUsers,
                       "user.add", error)) {
            return false;
        }
        aura::kernel::lib::BasicText<128> password;
        aura::kernel::lib::BasicText<128> confirmation;
        SecretResult asked = AskSecret("Mot de passe initial du compte :\n", password);
        if (asked == SecretResult::Ok) asked = AskSecret("Confirmez-le :\n", confirmation);
        security::Status status = security::Status::InvalidPassword;
        if (asked == SecretResult::Ok) {
            status = security::AddAccount(m_grant, name, display, password.View(),
                                          confirmation.View(), role, "preset0");
        }
        security::SecureZero(password.Data(), aura::kernel::lib::BasicText<128>::CAPACITY);
        security::SecureZero(confirmation.Data(), aura::kernel::lib::BasicText<128>::CAPACITY);
        if (asked != SecretResult::Ok) {
            SetError(error, asked == SecretResult::Cancelled ? "saisie annulee"
                                                              : "saisie impossible (terminal requis)");
            return false;
        }
        if (status != security::Status::Ok) return status_error(status);
        return MakeText(arena, "compte cree", result);
    }

    if (method == aura::kernel::lib::StringView{"remove"} || method == aura::kernel::lib::StringView{"role"} ||
        method == aura::kernel::lib::StringView{"rename"}) {
        aura::kernel::lib::StringView name;
        aura::kernel::lib::StringView value;
        const bool needs_value = method != aura::kernel::lib::StringView{"remove"};
        if (!Argument(arena, arguments, count, 0, name) ||
            (needs_value && !Argument(arena, arguments, count, 1, value))) {
            SetError(error, method == aura::kernel::lib::StringView{"remove"} ? "user.remove attend un identifiant"
                            : method == aura::kernel::lib::StringView{"role"} ? "user.role attend identifiant, role"
                                                                 : "user.rename attend identifiant, nom");
            return false;
        }
        security::AccountInfo target;
        if (!security::FindAccount(name, target)) return status_error(security::Status::NotFound);
        if (method == aura::kernel::lib::StringView{"rename"} && has_session &&
            name == aura::kernel::lib::StringView{current.name}) {
            // Son propre nom affiche : aucun droit particulier.
            const security::Status status = security::ChangeOwnDisplayName(value);
            if (status != security::Status::Ok) return status_error(status);
            return MakeText(arena, "nom affiche modifie", result);
        }
        security::Role role = target.role;
        if (method == aura::kernel::lib::StringView{"role"} && !security::ParseRole(value, role)) {
            SetError(error, "role inconnu : admin, coadmin, standard, limited");
            return false;
        }
        aura::kernel::lib::BasicText<64> action;
        action.Append("user.");
        action.Append(method);
        action.Append(' ');
        action.Append(name);
        if (!Authorize(privileged(target.role) || privileged(role) ? security::Permission::ManageAdmins
                                                                   : security::Permission::ManageUsers,
                       action.View(), error)) {
            return false;
        }
        security::Status status = security::Status::Ok;
        if (method == aura::kernel::lib::StringView{"remove"}) {
            status = security::RemoveAccount(m_grant, name);
        } else if (method == aura::kernel::lib::StringView{"role"}) {
            status = security::SetRole(m_grant, name, role);
        } else {
            status = security::SetDisplayName(m_grant, name, value);
        }
        if (status != security::Status::Ok) return status_error(status);
        return MakeText(arena, method == aura::kernel::lib::StringView{"remove"} ? "compte supprime"
                               : method == aura::kernel::lib::StringView{"role"} ? "role modifie"
                                                                    : "nom affiche modifie",
                        result);
    }

    SetError(error, "methode user inconnue");
    return false;
}

// ============================================================================
// SHELL, SOURIS, DATE
// ============================================================================

bool RuntimeHost::Shell(const aura::kernel::lib::StringView& method, const Value* arguments,
                        std::size_t count, ValueArena& arena, Value& result,
                        aura::kernel::lib::Text& error) {
    if (m_session == nullptr) {
        SetError(error, "session absente");
        return false;
    }
    if (method == aura::kernel::lib::StringView{"clear"}) {
        m_session->RequestClear();
        result = Value::Nil();
        return true;
    }
    if (method == aura::kernel::lib::StringView{"exit"}) {
        m_session->RequestExit();
        result = Value::Nil();
        return true;
    }
    if (method == aura::kernel::lib::StringView{"cwd"}) {
        return MakeText(arena, m_cwd.View(), result);
    }
    if (method == aura::kernel::lib::StringView{"goto"}) {
        aura::kernel::lib::StringView path;
        if (!Argument(arena, arguments, count, 0, path)) {
            SetError(error, "shell.goto attend un chemin");
            return false;
        }
        aura::kernel::lib::BasicText<256> resolved;
        if (!Resolve(path, resolved) || !IsDirectory(resolved.View())) {
            SetError(error, "repertoire introuvable");
            return false;
        }
        m_cwd.Assign(resolved.View());
        m_session->SetWorkingDirectory(resolved.View());
        result = Value::Bool(true);
        return true;
    }
    if (method == aura::kernel::lib::StringView{"history"}) {
        // Ancienne forme, conservee : les 24 dernieres commandes en liste.
        // history.list() affiche tout l'historique numerote.
        CommandHistory& history = CommandHistory::Shared();
        const std::size_t total = history.Count();
        const std::size_t shown = total < ValueArena::LIST_CAPACITY ? total : ValueArena::LIST_CAPACITY;
        Value items[ValueArena::LIST_CAPACITY]{};
        aura::kernel::lib::String line;
        for (std::size_t index = 0; index < shown; ++index) {
            if (!history.At(total - shown + index, line) || !MakeText(arena, line.View(), items[index])) {
                SetError(error, "arena pleine");
                return false;
            }
        }
        return MakeList(arena, items, shown, result);
    }
    if (method == aura::kernel::lib::StringView{"reset"}) {
        m_session->Reset();
        m_cwd.Assign("/");
        result = Value::Bool(true);
        return true;
    }
    SetError(error, "methode shell inconnue");
    return false;
}

// ============================================================================
// HISTORIQUE
// ============================================================================

namespace {

    /// `   12  commande` ; les lignes suivantes d'une commande sur plusieurs
    /// lignes sont alignees sous la premiere.
    void FormatHistoryEntry(aura::kernel::lib::String& output, std::size_t number,
                            aura::kernel::lib::StringView entry) {
        // Numero aligne a droite sur 5 colonnes.
        aura::kernel::lib::BasicText<24> digits;
        digits.AppendUnsigned(number);
        for (std::size_t pad = digits.Size(); pad < 5; ++pad) output.PushBack(' ');
        output.Append(digits.View());
        output.Append("  ");
        for (std::size_t index = 0; index < entry.Size(); ++index) {
            output.PushBack(entry[index]);
            if (entry[index] == '\n') output.Append("       ");
        }
        output.PushBack('\n');
    }

    [[nodiscard]] bool ContainsIgnoringCase(aura::kernel::lib::StringView text, aura::kernel::lib::StringView needle) {
        const auto lower = [](char character) {
            return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
        };
        if (needle.Empty()) return true;
        for (std::size_t start = 0; start + needle.Size() <= text.Size(); ++start) {
            std::size_t index = 0;
            while (index < needle.Size() && lower(text[start + index]) == lower(needle[index])) ++index;
            if (index == needle.Size()) return true;
        }
        return false;
    }

} /* namespace */

bool RuntimeHost::History(const aura::kernel::lib::StringView& method, const Value* arguments,
                          std::size_t count, ValueArena& arena, Value& result,
                          aura::kernel::lib::Text& error) {
    CommandHistory& history = CommandHistory::Shared();
    const std::size_t total = history.Count();
    aura::kernel::lib::String entry;

    if (method == aura::kernel::lib::StringView{"count"}) {
        result = Value::Int(static_cast<std::int64_t>(total));
        return true;
    }
    if (method == aura::kernel::lib::StringView{"list"}) {
        // history.list() : tout ; history.list(n) : les n dernieres.
        std::size_t shown = total;
        if (count > 0) {
            if (arguments[0].kind != ValueKind::Int || arguments[0].number < 0) {
                SetError(error, "history.list attend un nombre d'entrees");
                return false;
            }
            const auto requested = static_cast<std::size_t>(arguments[0].number);
            if (requested < shown) shown = requested;
        }
        aura::kernel::lib::String output;
        for (std::size_t index = total - shown; index < total; ++index) {
            if (history.At(index, entry)) FormatHistoryEntry(output, index + 1, entry.View());
        }
        if (total == 0) output.Append("historique vide\n");
        Write(output.View());
        result = Value::Nil();
        return true;
    }
    if (method == aura::kernel::lib::StringView{"search"}) {
        aura::kernel::lib::StringView needle;
        if (!Argument(arena, arguments, count, 0, needle)) {
            SetError(error, "history.search attend un texte");
            return false;
        }
        aura::kernel::lib::String output;
        std::size_t found = 0;
        for (std::size_t index = 0; index < total; ++index) {
            if (!history.At(index, entry) || !ContainsIgnoringCase(entry.View(), needle)) continue;
            FormatHistoryEntry(output, index + 1, entry.View());
            ++found;
        }
        if (found == 0) output.Append("aucune commande ne correspond\n");
        Write(output.View());
        result = Value::Int(static_cast<std::int64_t>(found));
        return true;
    }
    if (method == aura::kernel::lib::StringView{"remove"}) {
        if (count == 0 || arguments[0].kind != ValueKind::Int) {
            SetError(error, "history.remove attend un numero (voir history.list())");
            return false;
        }
        const std::int64_t number = arguments[0].number;
        if (number < 1 || static_cast<std::uint64_t>(number) > total ||
            !history.Remove(static_cast<std::size_t>(number - 1))) {
            SetError(error, "numero d'historique hors limites");
            return false;
        }
        result = Value::Bool(true);
        return true;
    }
    if (method == aura::kernel::lib::StringView{"clear"}) {
        history.Clear();
        result = Value::Int(static_cast<std::int64_t>(total));
        return true;
    }
    if (method == aura::kernel::lib::StringView{"export"}) {
        aura::kernel::lib::StringView path;
        if (!Argument(arena, arguments, count, 0, path)) {
            SetError(error, "history.export attend un chemin");
            return false;
        }
        aura::kernel::lib::BasicText<256> resolved;
        if (!Resolve(path, resolved)) {
            SetError(error, "chemin trop profond");
            return false;
        }
        if (IsSystemPath(resolved.View())) {
            aura::kernel::lib::BasicText<300> action;
            action.Append("history.export ");
            action.Append(resolved.View());
            if (!Authorize(security::Permission::SystemFiles, action.View(), error)) return false;
        }
        // Une commande par ligne, rejouable avec run() : les commandes de
        // plusieurs lignes restent telles quelles, le langage les accepte.
        aura::kernel::lib::String content;
        for (std::size_t index = 0; index < total; ++index) {
            if (!history.At(index, entry)) continue;
            content.Append(entry.View());
            content.PushBack('\n');
        }
        // Ecriture en une fois, puis troncature implicite par create.
        if (!FileWrite(resolved.View(), 0, content.View().Data(), content.GetLength(), true)) {
            SetError(error, "ecriture impossible");
            return false;
        }
        result = Value::Int(static_cast<std::int64_t>(total));
        return true;
    }
    SetError(error, "methode history inconnue");
    return false;
}

// ============================================================================
// AIDE ET SCRIPTS
// ============================================================================

bool RuntimeHost::OpenHelp(aura::kernel::lib::StringView topic) {
    if (!m_interactive || !m_requester.IsValid()) return false;
    const aura::kernel::proc::Message message =
        service::MakeShellResponseWith(0, topic, service::SHELL_HELP);
    for (int attempt = 0; attempt < 32; ++attempt) {
        if (aura::kernel::proc::Processes().Send(m_requester, message)) return true;
        (void)aura::kernel::sys::Yield();
    }
    return false;
}

bool RuntimeHost::ReadScript(aura::kernel::lib::StringView path, aura::kernel::lib::String& source,
                             aura::kernel::lib::Text& error) {
    aura::kernel::lib::BasicText<256> resolved;
    if (!Resolve(path, resolved)) {
        SetError(error, "run : chemin trop profond");
        return false;
    }
    if (IsAccountsPath(resolved.View())) {
        SetError(error, "run : fichier protege");
        return false;
    }
    aura::kernel::sys::FileStat stat;
    if (!FileStat(resolved.View(), stat) || stat.kind == 1) {
        error.Assign("run : script introuvable : ");
        error.Append(resolved.View());
        return false;
    }
    // Un fichier compile (.auc) porte aussi l'IR : limite plus large.
    const bool compiled = shell::lang::IsCompiledPath(resolved.View());
    if (stat.size > (compiled ? shell::lang::Interpreter::MAX_COMPILED_BYTES
                              : shell::lang::Interpreter::MAX_SCRIPT_BYTES)) {
        SetError(error, compiled ? "run : fichier compile trop long (256 Kio au plus)"
                                 : "run : script trop long (64 Kio au plus)");
        return false;
    }
    source.Clear();
    source.Reserve(static_cast<std::size_t>(stat.size) + 1);
    std::uint64_t offset = 0;
    while (offset < stat.size) {
        std::uint64_t read = 0;
        const std::uint64_t want = stat.size - offset < sizeof(m_io) ? stat.size - offset : sizeof(m_io);
        if (!FileRead(resolved.View(), offset, m_io, want, read) || read == 0) break;
        source.Append(aura::kernel::lib::StringView{m_io, static_cast<std::size_t>(read)});
        offset += read;
    }
    if (offset != stat.size) {
        SetError(error, "run : lecture impossible");
        return false;
    }
    return true;
}

bool RuntimeHost::WriteFile(aura::kernel::lib::StringView path, aura::kernel::lib::StringView bytes,
                            aura::kernel::lib::Text& error) {
    aura::kernel::lib::BasicText<256> resolved;
    if (!Resolve(path, resolved)) {
        SetError(error, "compile : chemin trop profond");
        return false;
    }
    if (IsAccountsPath(resolved.View())) {
        SetError(error, "compile : fichier protege");
        return false;
    }
    // Memes droits que file.write : /etc et /dev exigent SystemFiles.
    if (IsSystemPath(resolved.View())) {
        aura::kernel::lib::BasicText<300> action;
        action.Append("compile ");
        action.Append(resolved.View());
        if (!Authorize(security::Permission::SystemFiles, action.View(), error)) return false;
    }
    if (!FileWrite(resolved.View(), 0, bytes.Data(), bytes.Size(), true)) {
        SetError(error, "compile : ecriture impossible");
        return false;
    }
    return true;
}

bool RuntimeHost::Mouse(const aura::kernel::lib::StringView& method, const Value* arguments,
                        std::size_t count, ValueArena& arena, Value& result,
                        aura::kernel::lib::Text& error) {
    (void)arguments;
    (void)count;
    const InputState& state = SharedInput();
    if (method == aura::kernel::lib::StringView{"get_position"}) {
        Value items[2]{Value::Int(state.x), Value::Int(state.y)};
        return MakeList(arena, items, 2, result);
    }
    if (method == aura::kernel::lib::StringView{"is_left_button_down"}) {
        result = Value::Bool((state.buttons & 1u) != 0);
        return true;
    }
    if (method == aura::kernel::lib::StringView{"is_right_button_down"}) {
        result = Value::Bool((state.buttons & 2u) != 0);
        return true;
    }
    if (method == aura::kernel::lib::StringView{"is_middle_button_down"}) {
        result = Value::Bool((state.buttons & 4u) != 0);
        return true;
    }
    if (method == aura::kernel::lib::StringView{"get_info"} || method == aura::kernel::lib::StringView{"get_state"}) {
        aura::kernel::lib::Text text;
        text.Append("position : ");
        text.AppendSigned(state.x);
        text.Append(", ");
        text.AppendSigned(state.y);
        text.Append("\nboutons  : ");
        text.AppendUnsigned(state.buttons);
        text.Append("\nvalide   : ");
        text.Append(state.valid ? "oui" : "non");
        return MakeText(arena, text.View(), result);
    }
    SetError(error, "methode mouse inconnue");
    return false;
}

bool RuntimeHost::Service(const aura::kernel::lib::StringView& method, const Value* arguments,
                         std::size_t count, ValueArena& arena, Value& result,
                         aura::kernel::lib::Text& error) {
    supervisor::Action action = supervisor::Action::Status;
    bool needs_unit = false;
    if (method == aura::kernel::lib::StringView{"start"}) {
        action = supervisor::Action::Start;
        needs_unit = true;
    } else if (method == aura::kernel::lib::StringView{"stop"}) {
        action = supervisor::Action::Stop;
        needs_unit = true;
    } else if (method == aura::kernel::lib::StringView{"restart"}) {
        action = supervisor::Action::Restart;
        needs_unit = true;
    } else if (method == aura::kernel::lib::StringView{"status"}) {
        action = supervisor::Action::Status;
        needs_unit = true;
    } else if (method == aura::kernel::lib::StringView{"list"}) {
        action = supervisor::Action::List;
    } else if (method == aura::kernel::lib::StringView{"journal"}) {
        action = supervisor::Action::Journal;
    } else if (method == aura::kernel::lib::StringView{"reload"}) {
        action = supervisor::Action::Reload;
    } else {
        SetError(error, "methode service inconnue");
        return false;
    }

    aura::kernel::lib::StringView unit;
    if (needs_unit && !Argument(arena, arguments, count, 0, unit)) {
        SetError(error, "nom d'unite attendu");
        return false;
    }
    // Lire l'etat est libre ; le changer exige ManageServices.
    if (action == supervisor::Action::Start || action == supervisor::Action::Stop ||
        action == supervisor::Action::Restart || action == supervisor::Action::Reload) {
        aura::kernel::lib::BasicText<96> label;
        label.Append("service.");
        label.Append(method);
        if (!unit.Empty()) {
            label.Append(' ');
            label.Append(unit);
        }
        if (!Authorize(security::Permission::ManageServices, label.View(), error)) return false;
    }

    aura::kernel::lib::Text response;
    if (!supervisor::Call(action, unit, response)) {
        error = response;
        return false;
    }
    return MakeText(arena, response.View(), result);
}

bool RuntimeHost::Date(const aura::kernel::lib::StringView& method, const Value* arguments,
                       std::size_t count, ValueArena& arena, Value& result,
                       aura::kernel::lib::Text& error) {
    (void)arguments;
    (void)count;
    HAL::Rtc::DateTime now;
    const bool available = HAL::Rtc::Read(now);
    if (!available) {
        SetError(error, "horloge temps reel indisponible");
        return false;
    }
    if (method == aura::kernel::lib::StringView{"info"} || method == aura::kernel::lib::StringView{"now"}) {
        aura::kernel::lib::Text text;
        text.AppendUnsigned(now.year);
        text.Append('-');
        text.AppendUnsigned(now.month);
        text.Append('-');
        text.AppendUnsigned(now.day);
        text.Append(' ');
        text.AppendUnsigned(now.hour);
        text.Append(':');
        text.AppendUnsigned(now.minute);
        text.Append(':');
        text.AppendUnsigned(now.second);
        text.Append(" UTC");
        return MakeText(arena, text.View(), result);
    }
    if (method == aura::kernel::lib::StringView{"year"}) { result = Value::Int(now.year); return true; }
    if (method == aura::kernel::lib::StringView{"month"}) { result = Value::Int(now.month); return true; }
    if (method == aura::kernel::lib::StringView{"day"}) { result = Value::Int(now.day); return true; }
    if (method == aura::kernel::lib::StringView{"hour"}) { result = Value::Int(now.hour); return true; }
    if (method == aura::kernel::lib::StringView{"minute"}) { result = Value::Int(now.minute); return true; }
    if (method == aura::kernel::lib::StringView{"second"}) { result = Value::Int(now.second); return true; }
    if (method == aura::kernel::lib::StringView{"unix"}) {
        result = Value::Int(static_cast<std::int64_t>(HAL::Rtc::UnixTime()));
        return true;
    }
    if (method == aura::kernel::lib::StringView{"uptime"}) {
        result = Value::Int(static_cast<std::int64_t>(HAL::Timer::UptimeMs() / 1000));
        return true;
    }
    SetError(error, "methode date inconnue");
    return false;
}

bool RuntimeHost::App(const aura::kernel::lib::StringView& method, const Value* arguments,
                      std::size_t count, ValueArena& arena, Value& result,
                      aura::kernel::lib::Text& error) {
    if (method == aura::kernel::lib::StringView{"count"}) {
        result = Value::Int(static_cast<std::int64_t>(app::Count()));
        return true;
    }
    if (method == aura::kernel::lib::StringView{"list"}) {
        Value items[16]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; index < app::Count() && item_count < 16; ++index) {
            const app::Descriptor* descriptor = app::At(index);
            if (descriptor == nullptr) continue;
            aura::kernel::lib::BasicText<96> line;
            line.Append(descriptor->id);
            line.Append("  ");
            line.Append(descriptor->name);
            if (!MakeText(arena, line.View(), items[item_count])) {
                SetError(error, "arena pleine");
                return false;
            }
            ++item_count;
        }
        return MakeList(arena, items, item_count, result);
    }
    aura::kernel::lib::StringView id;
    if (!Argument(arena, arguments, count, 0, id)) {
        SetError(error, "identifiant d'application attendu");
        return false;
    }
    const app::Descriptor* descriptor = app::Find(id);
    if (descriptor == nullptr) {
        SetError(error, "application inconnue");
        return false;
    }
    if (method == aura::kernel::lib::StringView{"info"}) {
        aura::kernel::lib::Text text;
        text.Append("id          : ");
        text.Append(descriptor->id);
        text.Append("\nnom         : ");
        text.Append(descriptor->name);
        text.Append("\ndescription : ");
        text.Append(descriptor->description);
        text.Append("\nextensions  : ");
        text.Append(descriptor->extensions);
        return MakeText(arena, text.View(), result);
    }
    if (method == aura::kernel::lib::StringView{"launch"}) {
        aura::kernel::lib::StringView argument;
        if (count > 1 && !Argument(arena, arguments, count, 1, argument)) {
            SetError(error, "argument invalide");
            return false;
        }
        aura::kernel::proc::Pid pid{};
        aura::kernel::lib::Text launch_error;
        if (!app::Launch(id, argument, pid, launch_error)) {
            SetError(error, launch_error.View());
            return false;
        }
        result = Value::Int(static_cast<std::int64_t>(pid.Value()));
        return true;
    }
    SetError(error, "methode app inconnue");
    return false;
}

bool RuntimeHost::Display(const aura::kernel::lib::StringView& method, const Value* arguments,
                          std::size_t count, ValueArena& arena, Value& result,
                          aura::kernel::lib::Text& error) {
    (void)arguments;
    (void)count;
    aura::kernel::gfx::DisplayInfo info;
    const auto status = aura::kernel::sys::Display(info);
    if (!status.IsOk()) {
        SetError(error, aura::kernel::sys::Describe(status.error));
        return false;
    }
    if (method == aura::kernel::lib::StringView{"mode"}) {
        if (count < 2 || arguments[0].kind != ValueKind::Int ||
            arguments[1].kind != ValueKind::Int) {
            SetError(error, "display.mode attend largeur et hauteur");
            return false;
        }
        const auto width  = static_cast<std::uint32_t>(arguments[0].number);
        const auto height = static_cast<std::uint32_t>(arguments[1].number);
        if (width < 320 || height < 240 || width > 7680 || height > 4320) {
            SetError(error, "display.mode : resolution hors limites (320x240 a 7680x4320)");
            return false;
        }
        if (!Authorize(security::Permission::SystemSettings, "display.mode", error)) return false;
        const auto mode_status = aura::kernel::sys::DisplaySetMode(width, height, 32);
        if (!mode_status.IsOk()) {
            SetError(error, aura::kernel::sys::Describe(mode_status.error));
            return false;
        }
        aura::kernel::gfx::DisplayInfo updated;
        if (aura::kernel::sys::Display(updated).IsOk()) {
            aura::kernel::lib::BasicText<64> text;
            text.Append("mode ");
            text.AppendUnsigned(updated.width);
            text.Append('x');
            text.AppendUnsigned(updated.height);
            text.Append(", ");
            text.AppendUnsigned(updated.bpp);
            text.Append(" bpp");
            return MakeText(arena, text.View(), result);
        }
        result = Value::Bool(true);
        return true;
    }

    const gfx::DisplayLayout layout = gfx::LayoutFor(gfx::Size<std::int32_t>{
        static_cast<std::int32_t>(info.width),
        static_cast<std::int32_t>(info.height)});
    if (method == aura::kernel::lib::StringView{"width"}) {
        result = Value::Int(static_cast<std::int64_t>(info.width));
        return true;
    }
    if (method == aura::kernel::lib::StringView{"height"}) {
        result = Value::Int(static_cast<std::int64_t>(info.height));
        return true;
    }
    if (method == aura::kernel::lib::StringView{"logical_width"}) {
        result = Value::Int(layout.logical.width);
        return true;
    }
    if (method == aura::kernel::lib::StringView{"logical_height"}) {
        result = Value::Int(layout.logical.height);
        return true;
    }
    if (method == aura::kernel::lib::StringView{"info"}) {
        aura::kernel::lib::Text text;
        text.Append("physique    : ");
        text.AppendUnsigned(info.width);
        text.Append('x');
        text.AppendUnsigned(info.height);
        text.Append(", ");
        text.AppendUnsigned(info.bpp);
        text.Append(" bpp, pas ");
        text.AppendUnsigned(info.pitch);
        text.Append("\nlogique     : ");
        text.AppendSigned(layout.logical.width);
        text.Append('x');
        text.AppendSigned(layout.logical.height);
        text.Append("\ndestination : ");
        text.AppendSigned(layout.destination.x);
        text.Append(',');
        text.AppendSigned(layout.destination.y);
        text.Append(' ');
        text.AppendSigned(layout.destination.width);
        text.Append('x');
        text.AppendSigned(layout.destination.height);
        return MakeText(arena, text.View(), result);
    }
    SetError(error, "methode display inconnue");
    return false;
}

} /* namespace aura::runtime */
