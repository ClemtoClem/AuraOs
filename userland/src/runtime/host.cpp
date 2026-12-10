#include "runtime/host.hpp"

#include "app/application.hpp"
#include "dev/class.hpp"
#include "gfx/display_layout.hpp"
#include "hal/rtc.hpp"
#include "hal/timer.hpp"
#include "runtime/input_state.hpp"
#include "sched/task.hpp"
#include "shell/session.hpp"
#include "systemd/client.hpp"
#include "sys/abi.hpp"

namespace aura::runtime {

namespace {

    using namespace shell::lang;

    bool MakeText(ValueArena& arena, core::StringView text, Value& value) {
        return arena.MakeText(text, value);
    }

    bool MakeList(ValueArena& arena, const Value* items, std::size_t count,
                  Value& value) {
        return arena.MakeList(items, count, value);
    }

    void SetError(core::Text& error, core::StringView message) {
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
        switch (static_cast<kernel::dev::DeviceClass>(value)) {
        case kernel::dev::DeviceClass::Generic:             return "generique";
        case kernel::dev::DeviceClass::Block:               return "bloc";
        case kernel::dev::DeviceClass::Stream:              return "flux";
        case kernel::dev::DeviceClass::Network:             return "reseau";
        case kernel::dev::DeviceClass::Display:             return "affichage";
        case kernel::dev::DeviceClass::Input:               return "entree";
        case kernel::dev::DeviceClass::Audio:               return "audio";
        case kernel::dev::DeviceClass::Clock:               return "horloge";
        case kernel::dev::DeviceClass::Bus:                 return "bus";
        case kernel::dev::DeviceClass::Memory:              return "memoire";
        case kernel::dev::DeviceClass::InterruptController: return "interruptions";
        case kernel::dev::DeviceClass::Other:               return "autre";
        }
        return "?";
    }

    const char* TaskClassName(std::uint32_t value) {
        switch (static_cast<kernel::sched::TaskClass>(value)) {
        case kernel::sched::TaskClass::Kernel:  return "noyau";
        case kernel::sched::TaskClass::User:    return "utilisateur";
        case kernel::sched::TaskClass::Service: return "service";
        case kernel::sched::TaskClass::Driver:  return "pilote";
        case kernel::sched::TaskClass::Worker:  return "travailleur";
        case kernel::sched::TaskClass::Idle:    return "repos";
        case kernel::sched::TaskClass::Other:   return "autre";
        }
        return "?";
    }

    bool QueryDevice(std::size_t index, kernel::sys::DeviceRecord& record) {
        const auto result = kernel::sys::Invoke(
            kernel::sys::Number::DeviceList,
            kernel::sys::Args::Of(index,
                                  reinterpret_cast<std::uintptr_t>(&record)));
        return result.IsOk() && result.value == 1;
    }

    bool QueryDriver(std::size_t index, kernel::sys::DriverRecord& record) {
        const auto result = kernel::sys::Invoke(
            kernel::sys::Number::DriverList,
            kernel::sys::Args::Of(index,
                                  reinterpret_cast<std::uintptr_t>(&record)));
        return result.IsOk() && result.value == 1;
    }

    bool QueryProcess(std::size_t index, kernel::sys::ProcessRecord& record) {
        const auto result = kernel::sys::Invoke(
            kernel::sys::Number::ProcessList,
            kernel::sys::Args::Of(index,
                                  reinterpret_cast<std::uintptr_t>(&record)));
        return result.IsOk() && result.value == 1;
    }

    bool FileStat(const core::StringView path, kernel::sys::FileStat& record) {
        return kernel::sys::Invoke(
                   kernel::sys::Number::FileStat,
                   kernel::sys::Args::Of(
                       reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                       reinterpret_cast<std::uintptr_t>(&record)))
            .IsOk();
    }

    bool FileRead(const core::StringView path, std::uint64_t offset, void* buffer,
                  std::uint64_t size, std::uint64_t& read) {
        const auto result = kernel::sys::Invoke(
            kernel::sys::Number::FileRead,
            kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                  path.Size(), offset,
                                  reinterpret_cast<std::uintptr_t>(buffer), size));
        if (!result.IsOk()) {
            return false;
        }
        read = static_cast<std::uint64_t>(result.value);
        return true;
    }

    bool FileWrite(const core::StringView path, std::uint64_t offset,
                   const void* buffer, std::uint64_t size, bool create) {
        return kernel::sys::Invoke(
                   kernel::sys::Number::FileWrite,
                   kernel::sys::Args::Of(
                       reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                       offset, reinterpret_cast<std::uintptr_t>(buffer), size,
                       create ? 1 : 0))
            .IsOk();
    }

    bool IsDirectory(const core::StringView path) {
        kernel::sys::FileStat stat;
        return FileStat(path, stat) && stat.kind == 1;
    }

} /* namespace */

bool RuntimeHost::Argument(const ValueArena& arena, const Value* arguments,
                           std::size_t count, std::size_t index,
                           core::StringView& value) const {
    if (index >= count || arguments[index].kind != ValueKind::Text) {
        return false;
    }
    value = arena.Text(arguments[index]);
    return true;
}

bool RuntimeHost::Resolve(core::StringView path, core::BasicText<256>& absolute) const {
    absolute.Clear();
    core::BasicText<512> combined;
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
        absolute.Append(core::StringView{segments[segment], lengths[segment]});
    }
    return true;
}

bool RuntimeHost::Call(NativeNamespace ns, core::StringView method,
                       const Value* arguments, std::size_t count, ValueArena& arena,
                       Value& result, core::Text& error) {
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
    case NativeNamespace::None:
        break;
    }
    SetError(error, "namespace inconnu");
    return false;
}

// ============================================================================
// SYSTEME ET MEMOIRE
// ============================================================================

bool RuntimeHost::System(const core::StringView& method, const Value* arguments,
                         std::size_t count, ValueArena& arena, Value& result,
                         core::Text& error) {
    if (method == core::StringView{"info"}) {
        kernel::sys::MemoryInfo memory;
        const auto uptime = kernel::sys::UptimeMs();
        const auto memory_result = kernel::sys::Memory(memory);
        const auto pid = kernel::sys::Invoke(kernel::sys::Number::ProcessSelf,
                                             kernel::sys::Args{});
        core::Text text;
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
    if (method == core::StringView{"uptime"}) {
        const auto uptime = kernel::sys::UptimeMs();
        result = Value::Int(uptime.IsOk() ? uptime.value : 0);
        return true;
    }
    if (method == core::StringView{"sleep"}) {
        if (count == 0 || arguments[0].kind != ValueKind::Int || arguments[0].number < 0) {
            SetError(error, "sleep attend une duree en millisecondes");
            return false;
        }
        const auto slept = kernel::sys::Sleep(static_cast<std::uint64_t>(arguments[0].number));
        if (!slept.IsOk()) {
            SetError(error, kernel::sys::Describe(slept.error));
            return false;
        }
        result = Value::Nil();
        return true;
    }
    if (method == core::StringView{"cpu"}) {
        kernel::sys::CpuStats stats;
        const auto status = kernel::sys::CpuInformation(stats);
        if (!status.IsOk()) {
            SetError(error, kernel::sys::Describe(status.error));
            return false;
        }
        core::Text text;
        text.Append("coeurs   : ");
        text.AppendUnsigned(stats.online);
        text.Append('/');
        text.AppendUnsigned(stats.count);
        text.Append(" en ligne\n");
        for (std::uint32_t index = 0;
             index < stats.count && index < kernel::sys::MAX_CPU_RECORDS; ++index) {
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
    if (method == core::StringView{"poweroff"}) {
        const auto status = kernel::sys::Invoke(kernel::sys::Number::Shutdown,
                                                kernel::sys::Args{});
        if (status.IsOk()) {
            // Une extinction reussie ne revient pas ; si le firmware a rendu la
            // main, c'est qu'il n'a pas applique la demande.
            result = Value::Nil();
            return true;
        }
        SetError(error, kernel::sys::Describe(status.error));
        return false;
    }
    if (method == core::StringView{"reboot"}) {
        const auto status = kernel::sys::Invoke(kernel::sys::Number::Restart,
                                                kernel::sys::Args{});
        if (status.IsOk()) {
            result = Value::Nil();
            return true;
        }
        SetError(error, kernel::sys::Describe(status.error));
        return false;
    }
    SetError(error, "methode system inconnue");
    return false;
}

bool RuntimeHost::Memory(const core::StringView& method, const Value* arguments,
                         std::size_t count, ValueArena& arena, Value& result,
                         core::Text& error) {
    (void)arguments;
    (void)count;
    if (method != core::StringView{"info"}) {
        SetError(error, "methode memory inconnue");
        return false;
    }
    kernel::sys::MemoryInfo memory;
    const auto status = kernel::sys::Memory(memory);
    if (!status.IsOk()) {
        SetError(error, kernel::sys::Describe(status.error));
        return false;
    }
    core::Text text;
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

bool RuntimeHost::File(const core::StringView& method, const Value* arguments,
                       std::size_t count, ValueArena& arena, Value& result,
                       core::Text& error) {
    core::StringView path;
    if (!Argument(arena, arguments, count, 0, path)) {
        SetError(error, "chemin attendu");
        return false;
    }
    core::BasicText<256> resolved;
    if (!Resolve(path, resolved)) {
        SetError(error, "chemin trop profond");
        return false;
    }

    if (method == core::StringView{"read"}) {
        kernel::sys::FileStat stat;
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
        return MakeText(arena, core::StringView{m_io, static_cast<std::size_t>(read)},
                        result);
    }

    if (method == core::StringView{"write"} || method == core::StringView{"create"}) {
        core::StringView content;
        if (method == core::StringView{"write"} && !Argument(arena, arguments, count, 1, content)) {
            SetError(error, "contenu attendu");
            return false;
        }
        if (method == core::StringView{"create"} && count > 1) {
            (void)Argument(arena, arguments, count, 1, content);
        }
        std::uint64_t offset = 0;
        if (count > 2 && arguments[2].kind == ValueKind::Text &&
            arena.Text(arguments[2]) == core::StringView{"append"}) {
            kernel::sys::FileStat stat;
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

    if (method == core::StringView{"info"}) {
        kernel::sys::FileStat stat;
        if (!FileStat(resolved.View(), stat)) {
            SetError(error, "fichier introuvable");
            return false;
        }
        core::Text text;
        text.Append(resolved.View());
        text.Append("\ntaille : ");
        text.AppendUnsigned(stat.size);
        text.Append(" octets\nliens  : ");
        text.AppendUnsigned(stat.links);
        text.Append("\ntype   : ");
        text.Append(stat.kind == 1 ? "repertoire" : "fichier");
        return MakeText(arena, text.View(), result);
    }

    if (method == core::StringView{"size"}) {
        kernel::sys::FileStat stat;
        if (!FileStat(resolved.View(), stat)) {
            SetError(error, "fichier introuvable");
            return false;
        }
        result = Value::Int(static_cast<std::int64_t>(stat.size));
        return true;
    }

    if (method == core::StringView{"exists"}) {
        kernel::sys::FileStat stat;
        result = Value::Bool(FileStat(resolved.View(), stat));
        return true;
    }

    if (method == core::StringView{"remove"}) {
        const auto status = kernel::sys::Invoke(
            kernel::sys::Number::FileRemove,
            kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(resolved.CStr()),
                                  resolved.Size()));
        result = Value::Bool(status.IsOk());
        return true;
    }

    SetError(error, "methode file inconnue");
    return false;
}

bool RuntimeHost::Directory(const core::StringView& method, const Value* arguments,
                            std::size_t count, ValueArena& arena, Value& result,
                            core::Text& error) {
    core::StringView path;
    if (count != 0 && !Argument(arena, arguments, count, 0, path)) {
        path = core::StringView{"."};
    }
    core::BasicText<256> resolved;
    if (!Resolve(path.Empty() ? core::StringView{"."} : path, resolved)) {
        SetError(error, "chemin trop profond");
        return false;
    }

    if (method == core::StringView{"create"}) {
        const auto status = kernel::sys::Invoke(
            kernel::sys::Number::DirectoryCreate,
            kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(resolved.CStr()),
                                  resolved.Size()));
        result = Value::Bool(status.IsOk());
        return true;
    }

    if (method == core::StringView{"list"}) {
        Value items[24]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; item_count < 24; ++index) {
            kernel::sys::DirectoryRecord record;
            const auto status = kernel::sys::Invoke(
                kernel::sys::Number::DirectoryList,
                kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(resolved.CStr()), resolved.Size(),
                    index, reinterpret_cast<std::uintptr_t>(&record)));
            if (!status.IsOk() || status.value == 0) {
                break;
            }
            if (!MakeText(arena, core::StringView{record.name}, items[item_count])) {
                SetError(error, "arena pleine");
                return false;
            }
            ++item_count;
        }
        return MakeList(arena, items, item_count, result);
    }

    if (method == core::StringView{"info"}) {
        std::size_t entries = 0;
        for (std::size_t index = 0;; ++index) {
            kernel::sys::DirectoryRecord record;
            const auto status = kernel::sys::Invoke(
                kernel::sys::Number::DirectoryList,
                kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(resolved.CStr()), resolved.Size(),
                    index, reinterpret_cast<std::uintptr_t>(&record)));
            if (!status.IsOk() || status.value == 0) {
                break;
            }
            ++entries;
        }
        core::Text text;
        text.Append("repertoire : ");
        text.Append(resolved.View());
        text.Append("\nentrees    : ");
        text.AppendUnsigned(entries);
        return MakeText(arena, text.View(), result);
    }

    if (method == core::StringView{"exists"}) {
        result = Value::Bool(IsDirectory(resolved.View()));
        return true;
    }

    SetError(error, "methode directory inconnue");
    return false;
}

// ============================================================================
// PERIPHERIQUES
// ============================================================================

bool RuntimeHost::Device(const core::StringView& method, const Value* arguments,
                         std::size_t count, ValueArena& arena, Value& result,
                         core::Text& error) {
    if (method == core::StringView{"list"}) {
        Value items[24]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; item_count < 24; ++index) {
            kernel::sys::DeviceRecord record;
            if (!QueryDevice(index, record)) {
                break;
            }
            core::BasicText<128> line;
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

    if (method == core::StringView{"count"}) {
        std::size_t total = 0;
        kernel::sys::DeviceRecord record;
        while (QueryDevice(total, record)) {
            ++total;
        }
        result = Value::Int(static_cast<std::int64_t>(total));
        return true;
    }

    if (method == core::StringView{"info"} || method == core::StringView{"get_id"} ||
        method == core::StringView{"get_name"}) {
        core::StringView requested;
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
        kernel::sys::DeviceRecord record;
        for (std::size_t index = 0;; ++index) {
            if (!QueryDevice(index, record)) {
                SetError(error, "peripherique introuvable");
                return false;
            }
            if ((numeric && static_cast<std::int64_t>(index) == id) ||
                (!numeric && core::StringView{record.name} == requested)) {
                break;
            }
        }
        if (method == core::StringView{"get_name"}) {
            return MakeText(arena, core::StringView{record.name}, result);
        }
        if (method == core::StringView{"get_id"}) {
            for (std::size_t index = 0;; ++index) {
                kernel::sys::DeviceRecord candidate;
                if (!QueryDevice(index, candidate)) break;
                if (core::StringView{candidate.name} == core::StringView{record.name}) {
                    result = Value::Int(static_cast<std::int64_t>(index));
                    return true;
                }
            }
            result = Value::Int(-1);
            return true;
        }
        core::Text text;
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

bool RuntimeHost::Driver(const core::StringView& method, const Value* arguments,
                         std::size_t count, ValueArena& arena, Value& result,
                         core::Text& error) {
    (void)arguments;
    (void)count;
    if (method == core::StringView{"list"}) {
        Value items[24]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; item_count < 24; ++index) {
            kernel::sys::DriverRecord record;
            if (!QueryDriver(index, record)) break;
            if (!MakeText(arena, core::StringView{record.name}, items[item_count])) {
                SetError(error, "arena pleine");
                return false;
            }
            ++item_count;
        }
        return MakeList(arena, items, item_count, result);
    }
    if (method == core::StringView{"count"}) {
        std::size_t total = 0;
        kernel::sys::DriverRecord record;
        while (QueryDriver(total, record)) ++total;
        result = Value::Int(static_cast<std::int64_t>(total));
        return true;
    }
    SetError(error, "methode driver inconnue");
    return false;
}

bool RuntimeHost::Disk(const core::StringView& method, const Value* arguments,
                       std::size_t count, ValueArena& arena, Value& result,
                       core::Text& error) {
    if (method == core::StringView{"list"}) {
        Value items[24]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; item_count < 24; ++index) {
            kernel::sys::DeviceRecord record;
            if (!QueryDevice(index, record)) break;
            if (record.device_class !=
                static_cast<std::uint32_t>(kernel::dev::DeviceClass::Block)) {
                continue;
            }
            core::BasicText<128> line;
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
    if (method == core::StringView{"info"} || method == core::StringView{"get_name"}) {
        core::StringView requested;
        if (!Argument(arena, arguments, count, 0, requested)) {
            requested = core::StringView{"virtio"};
        }
        for (std::size_t index = 0;; ++index) {
            kernel::sys::DeviceRecord record;
            if (!QueryDevice(index, record)) {
                SetError(error, "disque introuvable");
                return false;
            }
            if (record.device_class ==
                    static_cast<std::uint32_t>(kernel::dev::DeviceClass::Block) &&
                (core::StringView{record.name}.StartsWith(requested) ||
                 core::StringView{record.compatible}.StartsWith(requested))) {
                core::Text text;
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

bool RuntimeHost::Task(const core::StringView& method, const Value* arguments,
                       std::size_t count, ValueArena& arena, Value& result,
                       core::Text& error) {
    if (method == core::StringView{"list"}) {
        Value items[24]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; item_count < 24; ++index) {
            kernel::sys::ProcessRecord record;
            if (!QueryProcess(index, record)) break;
            core::BasicText<128> line;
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
    if (method == core::StringView{"count"}) {
        std::size_t total = 0;
        kernel::sys::ProcessRecord record;
        while (QueryProcess(total, record)) ++total;
        result = Value::Int(static_cast<std::int64_t>(total));
        return true;
    }
    if (method == core::StringView{"info"}) {
        std::uint32_t pid = 0;
        core::StringView name;
        bool by_name = false;
        if (count != 0) {
            if (arguments[0].kind == ValueKind::Int) {
                pid = static_cast<std::uint32_t>(arguments[0].number);
            } else if (Argument(arena, arguments, count, 0, name)) {
                by_name = true;
            }
        }
        for (std::size_t index = 0;; ++index) {
            kernel::sys::ProcessRecord record;
            if (!QueryProcess(index, record)) {
                SetError(error, "tache introuvable");
                return false;
            }
            if ((by_name && core::StringView{record.name} == name) ||
                (!by_name && record.pid == pid)) {
                core::Text text;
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
    if (method == core::StringView{"kill"}) {
        if (count == 0) {
            SetError(error, "task.kill attend un pid");
            return false;
        }
        std::uint32_t pid = 0;
        if (arguments[0].kind == ValueKind::Int) {
            pid = static_cast<std::uint32_t>(arguments[0].number);
        } else {
            core::StringView name;
            if (!Argument(arena, arguments, count, 0, name)) {
                SetError(error, "pid ou nom attendu");
                return false;
            }
            for (std::size_t index = 0;; ++index) {
                kernel::sys::ProcessRecord record;
                if (!QueryProcess(index, record)) {
                    SetError(error, "tache introuvable");
                    return false;
                }
                if (core::StringView{record.name} == name) {
                    pid = record.pid;
                    break;
                }
            }
        }
        const auto status = kernel::sys::Invoke(
            kernel::sys::Number::ProcessStop, kernel::sys::Args::Of(pid));
        result = Value::Bool(status.IsOk());
        return true;
    }
    SetError(error, "methode task inconnue");
    return false;
}

bool RuntimeHost::User(const core::StringView& method, const Value* arguments,
                       std::size_t count, ValueArena& arena, Value& result,
                       core::Text& error) {
    (void)arguments;
    (void)count;
    if (method == core::StringView{"list"} || method == core::StringView{"list_name"}) {
        Value item;
        if (!MakeText(arena, core::StringView{"root"}, item)) {
            SetError(error, "arena pleine");
            return false;
        }
        return MakeList(arena, &item, 1, result);
    }
    if (method == core::StringView{"get_id"}) {
        result = Value::Int(0);
        return true;
    }
    if (method == core::StringView{"get_name"}) {
        return MakeText(arena, core::StringView{"root"}, result);
    }
    if (method == core::StringView{"info"}) {
        return MakeText(arena, core::StringView{"utilisateur : root\nuid : 0\ngid : 0\n"},
                        result);
    }
    SetError(error, "methode user inconnue");
    return false;
}

// ============================================================================
// SHELL, SOURIS, DATE
// ============================================================================

bool RuntimeHost::Shell(const core::StringView& method, const Value* arguments,
                        std::size_t count, ValueArena& arena, Value& result,
                        core::Text& error) {
    if (m_session == nullptr) {
        SetError(error, "session absente");
        return false;
    }
    if (method == core::StringView{"clear"}) {
        m_session->RequestClear();
        result = Value::Nil();
        return true;
    }
    if (method == core::StringView{"exit"}) {
        m_session->RequestExit();
        result = Value::Nil();
        return true;
    }
    if (method == core::StringView{"cwd"}) {
        return MakeText(arena, m_cwd.View(), result);
    }
    if (method == core::StringView{"goto"}) {
        core::StringView path;
        if (!Argument(arena, arguments, count, 0, path)) {
            SetError(error, "shell.goto attend un chemin");
            return false;
        }
        core::BasicText<256> resolved;
        if (!Resolve(path, resolved) || !IsDirectory(resolved.View())) {
            SetError(error, "repertoire introuvable");
            return false;
        }
        m_cwd.Assign(resolved.View());
        m_session->SetWorkingDirectory(resolved.View());
        result = Value::Bool(true);
        return true;
    }
    if (method == core::StringView{"history"}) {
        Value items[16]{};
        const std::size_t history_count =
            m_session->HistoryCount() < 16 ? m_session->HistoryCount() : 16;
        for (std::size_t index = 0; index < history_count; ++index) {
            if (!MakeText(arena, m_session->HistoryAt(index), items[index])) {
                SetError(error, "arena pleine");
                return false;
            }
        }
        return MakeList(arena, items, history_count, result);
    }
    if (method == core::StringView{"reset"}) {
        m_session->Reset();
        m_cwd.Assign("/");
        result = Value::Bool(true);
        return true;
    }
    SetError(error, "methode shell inconnue");
    return false;
}

bool RuntimeHost::Mouse(const core::StringView& method, const Value* arguments,
                        std::size_t count, ValueArena& arena, Value& result,
                        core::Text& error) {
    (void)arguments;
    (void)count;
    const InputState& state = SharedInput();
    if (method == core::StringView{"get_position"}) {
        Value items[2]{Value::Int(state.x), Value::Int(state.y)};
        return MakeList(arena, items, 2, result);
    }
    if (method == core::StringView{"is_left_button_down"}) {
        result = Value::Bool((state.buttons & 1u) != 0);
        return true;
    }
    if (method == core::StringView{"is_right_button_down"}) {
        result = Value::Bool((state.buttons & 2u) != 0);
        return true;
    }
    if (method == core::StringView{"is_middle_button_down"}) {
        result = Value::Bool((state.buttons & 4u) != 0);
        return true;
    }
    if (method == core::StringView{"get_info"} || method == core::StringView{"get_state"}) {
        core::Text text;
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

bool RuntimeHost::Service(const core::StringView& method, const Value* arguments,
                         std::size_t count, ValueArena& arena, Value& result,
                         core::Text& error) {
    systemd::Action action = systemd::Action::Status;
    bool needs_unit = false;
    if (method == core::StringView{"start"}) {
        action = systemd::Action::Start;
        needs_unit = true;
    } else if (method == core::StringView{"stop"}) {
        action = systemd::Action::Stop;
        needs_unit = true;
    } else if (method == core::StringView{"restart"}) {
        action = systemd::Action::Restart;
        needs_unit = true;
    } else if (method == core::StringView{"status"}) {
        action = systemd::Action::Status;
        needs_unit = true;
    } else if (method == core::StringView{"list"}) {
        action = systemd::Action::List;
    } else if (method == core::StringView{"journal"}) {
        action = systemd::Action::Journal;
    } else if (method == core::StringView{"reload"}) {
        action = systemd::Action::Reload;
    } else {
        SetError(error, "methode service inconnue");
        return false;
    }

    core::StringView unit;
    if (needs_unit && !Argument(arena, arguments, count, 0, unit)) {
        SetError(error, "nom d'unite attendu");
        return false;
    }

    core::Text response;
    if (!systemd::Call(action, unit, response)) {
        error = response;
        return false;
    }
    return MakeText(arena, response.View(), result);
}

bool RuntimeHost::Date(const core::StringView& method, const Value* arguments,
                       std::size_t count, ValueArena& arena, Value& result,
                       core::Text& error) {
    (void)arguments;
    (void)count;
    HAL::Rtc::DateTime now;
    const bool available = HAL::Rtc::Read(now);
    if (!available) {
        SetError(error, "horloge temps reel indisponible");
        return false;
    }
    if (method == core::StringView{"info"} || method == core::StringView{"now"}) {
        core::Text text;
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
    if (method == core::StringView{"year"}) { result = Value::Int(now.year); return true; }
    if (method == core::StringView{"month"}) { result = Value::Int(now.month); return true; }
    if (method == core::StringView{"day"}) { result = Value::Int(now.day); return true; }
    if (method == core::StringView{"hour"}) { result = Value::Int(now.hour); return true; }
    if (method == core::StringView{"minute"}) { result = Value::Int(now.minute); return true; }
    if (method == core::StringView{"second"}) { result = Value::Int(now.second); return true; }
    if (method == core::StringView{"unix"}) {
        result = Value::Int(static_cast<std::int64_t>(HAL::Rtc::UnixTime()));
        return true;
    }
    if (method == core::StringView{"uptime"}) {
        result = Value::Int(static_cast<std::int64_t>(HAL::Timer::UptimeMs() / 1000));
        return true;
    }
    SetError(error, "methode date inconnue");
    return false;
}

bool RuntimeHost::App(const core::StringView& method, const Value* arguments,
                      std::size_t count, ValueArena& arena, Value& result,
                      core::Text& error) {
    if (method == core::StringView{"count"}) {
        result = Value::Int(static_cast<std::int64_t>(app::Count()));
        return true;
    }
    if (method == core::StringView{"list"}) {
        Value items[16]{};
        std::size_t item_count = 0;
        for (std::size_t index = 0; index < app::Count() && item_count < 16; ++index) {
            const app::Descriptor* descriptor = app::At(index);
            if (descriptor == nullptr) continue;
            core::BasicText<96> line;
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
    core::StringView id;
    if (!Argument(arena, arguments, count, 0, id)) {
        SetError(error, "identifiant d'application attendu");
        return false;
    }
    const app::Descriptor* descriptor = app::Find(id);
    if (descriptor == nullptr) {
        SetError(error, "application inconnue");
        return false;
    }
    if (method == core::StringView{"info"}) {
        core::Text text;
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
    if (method == core::StringView{"launch"}) {
        core::StringView argument;
        if (count > 1 && !Argument(arena, arguments, count, 1, argument)) {
            SetError(error, "argument invalide");
            return false;
        }
        kernel::proc::Pid pid{};
        core::Text launch_error;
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

bool RuntimeHost::Display(const core::StringView& method, const Value* arguments,
                          std::size_t count, ValueArena& arena, Value& result,
                          core::Text& error) {
    (void)arguments;
    (void)count;
    kernel::gfx::DisplayInfo info;
    const auto status = kernel::sys::Display(info);
    if (!status.IsOk()) {
        SetError(error, kernel::sys::Describe(status.error));
        return false;
    }
    const gfx::DisplayLayout layout = gfx::LayoutFor(gfx::Size<std::int32_t>{
        static_cast<std::int32_t>(info.width),
        static_cast<std::int32_t>(info.height)});
    if (method == core::StringView{"width"}) {
        result = Value::Int(static_cast<std::int64_t>(info.width));
        return true;
    }
    if (method == core::StringView{"height"}) {
        result = Value::Int(static_cast<std::int64_t>(info.height));
        return true;
    }
    if (method == core::StringView{"logical_width"}) {
        result = Value::Int(layout.logical.width);
        return true;
    }
    if (method == core::StringView{"logical_height"}) {
        result = Value::Int(layout.logical.height);
        return true;
    }
    if (method == core::StringView{"info"}) {
        core::Text text;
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
