#include "systemd/manager.hpp"

#include "app/application.hpp"
#include "config/flat_json.hpp"
#include "hal/timer.hpp"
#include "proc/process.hpp"
#include "sched/runtime.hpp"
#include "service/services.hpp"
#include "sys/abi.hpp"

namespace aura::systemd {

namespace {

    constinit Manager g_manager;
    kernel::proc::Pid g_init_pid{};

    struct DefaultUnit {
        const char* name;
        const char* description;
        const char* exec;
        UnitType type;
        const char* require_list;
        const char* wants;
        const char* after;
        RestartPolicy restart;
        bool enabled;
    };

    constexpr DefaultUnit DEFAULTS[] = {
        {"input.service", "Clavier et souris PS/2", "input", UnitType::Service,
         "", "", "", RestartPolicy::Always, true},
        {"device.service", "Inventaire des peripheriques", "device", UnitType::Service,
         "", "", "", RestartPolicy::OnFailure, true},
        {"display.service", "Compositeur et fenetres", "display", UnitType::Service,
         "input.service", "device.service", "input.service,device.service",
         RestartPolicy::Always, true},
        {"shell.service", "Interpreteur Aura Shell", "shell", UnitType::Service,
         "input.service", "device.service", "display.service,input.service",
         RestartPolicy::Always, true},
        {"terminal.app", "Terminal et parametres", "terminal", UnitType::Application,
         "display.service", "shell.service", "display.service,shell.service",
         RestartPolicy::OnFailure, true},
        {"basic.target", "Services de base", "", UnitType::Target,
         "input.service,device.service", "", "", RestartPolicy::Never, true},
        {"graphical.target", "Bureau et applications", "", UnitType::Target,
         "display.service,shell.service,input.service,device.service",
         "terminal.app", "basic.target", RestartPolicy::Never, true},
        {"default.target", "Cible par defaut", "", UnitType::Target,
         "graphical.target", "", "", RestartPolicy::Never, true},
    };

    [[nodiscard]] bool WriteFile(core::StringView path, core::StringView data) {
        return kernel::sys::Invoke(
                   kernel::sys::Number::FileWrite,
                   kernel::sys::Args::Of(
                       reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(), 0,
                       reinterpret_cast<std::uintptr_t>(data.Data()), data.Size(), 1))
            .IsOk();
    }

    [[nodiscard]] bool ReadFile(core::StringView path, core::BasicText<2048>& output) {
        kernel::sys::FileStat stat;
        const auto stated = kernel::sys::Invoke(
            kernel::sys::Number::FileStat,
            kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                  path.Size(),
                                  reinterpret_cast<std::uintptr_t>(&stat)));
        if (!stated.IsOk() || stat.size >= 2048) return false;
        char buffer[2048]{};
        const std::uint64_t read = static_cast<std::uint64_t>(
            kernel::sys::Invoke(
                kernel::sys::Number::FileRead,
                kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(path.Data()),
                                      path.Size(), 0,
                                      reinterpret_cast<std::uintptr_t>(buffer),
                                      stat.size))
                .value);
        if (read > sizeof(buffer)) return false;
        output.Assign(core::StringView{buffer, static_cast<std::size_t>(read)});
        return true;
    }

    [[nodiscard]] bool IsDirectory(core::StringView path) {
        kernel::sys::FileStat stat;
        return kernel::sys::Invoke(
                   kernel::sys::Number::FileStat,
                   kernel::sys::Args::Of(
                       reinterpret_cast<std::uintptr_t>(path.Data()), path.Size(),
                       reinterpret_cast<std::uintptr_t>(&stat)))
                   .IsOk() &&
               stat.kind == 1;
    }

    [[nodiscard]] bool MakeDirectory(core::StringView path) {
        return kernel::sys::Invoke(
                   kernel::sys::Number::DirectoryCreate,
                   kernel::sys::Args::Of(
                       reinterpret_cast<std::uintptr_t>(path.Data()), path.Size()))
            .IsOk();
    }

    [[nodiscard]] UnitType ParseType(core::StringView text) {
        if (text == core::StringView{"target"}) return UnitType::Target;
        if (text == core::StringView{"application"}) return UnitType::Application;
        return UnitType::Service;
    }

    [[nodiscard]] service::Service ServiceFor(core::StringView exec) {
        if (exec == core::StringView{"display"}) return service::Service::Display;
        if (exec == core::StringView{"shell"}) return service::Service::Shell;
        if (exec == core::StringView{"input"}) return service::Service::Input;
        if (exec == core::StringView{"device"}) return service::Service::Device;
        return service::Service::None;
    }

} /* namespace */

const char* Describe(UnitType type) {
    switch (type) {
    case UnitType::Service: return "service";
    case UnitType::Application: return "application";
    case UnitType::Target: return "target";
    }
    return "?";
}

const char* Describe(UnitState state) {
    switch (state) {
    case UnitState::Inactive: return "inactive";
    case UnitState::Activating: return "activation";
    case UnitState::Active: return "active";
    case UnitState::Deactivating: return "desactivation";
    case UnitState::Failed: return "echec";
    }
    return "?";
}

const char* Describe(RestartPolicy policy) {
    switch (policy) {
    case RestartPolicy::Never: return "never";
    case RestartPolicy::OnFailure: return "on-failure";
    case RestartPolicy::Always: return "always";
    }
    return "?";
}

RestartPolicy ParseRestart(core::StringView value) {
    if (value == core::StringView{"always"}) return RestartPolicy::Always;
    if (value == core::StringView{"on-failure"}) return RestartPolicy::OnFailure;
    return RestartPolicy::Never;
}

Manager& Instance() {
    return g_manager;
}

kernel::proc::Pid InitPid() {
    return g_init_pid;
}

bool Manager::EnsureConfigDirectory(core::Text& error) {
    if (!IsDirectory(core::StringView{"/etc"})) {
        (void)MakeDirectory(core::StringView{"/etc"});
    }
    if (!IsDirectory(core::StringView{"/etc/aura"})) {
        (void)MakeDirectory(core::StringView{"/etc/aura"});
    }
    if (!IsDirectory(core::StringView{"/etc/aura/systemd"})) {
        (void)MakeDirectory(core::StringView{"/etc/aura/systemd"});
    }
    if (!IsDirectory(core::StringView{"/etc/aura/systemd"})) {
        error.Assign("impossible de creer /etc/aura/systemd");
        return false;
    }
    return true;
}

bool Manager::WriteDefaultFiles(core::Text& error) {
    if (!EnsureConfigDirectory(error)) return false;
    for (const DefaultUnit& definition : DEFAULTS) {
        core::BasicText<128> path;
        path.Append("/etc/aura/systemd/");
        path.Append(definition.name);
        path.Append(".json");
        kernel::sys::FileStat stat;
        if (kernel::sys::Invoke(
                kernel::sys::Number::FileStat,
                kernel::sys::Args::Of(
                    reinterpret_cast<std::uintptr_t>(path.CStr()), path.Size(),
                    reinterpret_cast<std::uintptr_t>(&stat)))
                .IsOk()) {
            continue;  // ne jamais ecraser une configuration utilisateur
        }
        config::FlatJson json;
        (void)json.SetString("name", definition.name);
        (void)json.SetString("description", definition.description);
        if (definition.exec[0] != '\0') (void)json.SetString("exec", definition.exec);
        (void)json.SetString("type", Describe(definition.type));
        (void)json.SetString("requires", definition.require_list);
        (void)json.SetString("wants", definition.wants);
        (void)json.SetString("after", definition.after);
        (void)json.SetString("restart", Describe(definition.restart));
        (void)json.SetBoolean("enabled", definition.enabled);
        core::BasicText<2048> output;
        (void)json.Save(output);
        if (!WriteFile(path.View(), output.View())) {
            error.Assign("ecriture d'une unite impossible");
            return false;
        }
    }
    return true;
}

bool Manager::AddUnit(const Unit& unit, core::Text& error) {
    if (m_count >= MAX_UNITS) {
        error.Assign("trop d'unites systemd");
        return false;
    }
    if (Find(unit.name) != nullptr) {
        error.Assign("unite en double");
        return false;
    }
    m_units[m_count++] = unit;
    return true;
}

bool Manager::ParseJsonUnit(core::StringView path, core::StringView content,
                            core::Text& error) {
    (void)path;
    config::FlatJson json;
    if (!json.Parse(content)) {
        error.Assign(json.Error().View());
        return false;
    }
    Unit unit{};
    const core::StringView name = json.String("name");
    if (name.Empty()) {
        error.Assign("unite sans nom");
        return false;
    }
    for (std::size_t index = 0; index < name.Size() && index < sizeof(unit.name) - 1;
         ++index) unit.name[index] = name[index];
    const core::StringView description = json.String("description");
    for (std::size_t index = 0;
         index < description.Size() && index < sizeof(unit.description) - 1; ++index) {
        unit.description[index] = description[index];
    }
    const core::StringView exec = json.String("exec");
    for (std::size_t index = 0; index < exec.Size() && index < sizeof(unit.exec) - 1;
         ++index) unit.exec[index] = exec[index];
    const core::StringView require_list = json.String("requires");
    for (std::size_t index = 0;
         index < require_list.Size() && index < sizeof(unit.require_list) - 1; ++index) {
        unit.require_list[index] = require_list[index];
    }
    const core::StringView wants = json.String("wants");
    for (std::size_t index = 0; index < wants.Size() && index < sizeof(unit.wants) - 1;
         ++index) unit.wants[index] = wants[index];
    const core::StringView after = json.String("after");
    for (std::size_t index = 0; index < after.Size() && index < sizeof(unit.after) - 1;
         ++index) unit.after[index] = after[index];
    unit.type = ParseType(json.String("type", "service"));
    unit.restart = ParseRestart(json.String("restart", "never"));
    unit.enabled = json.Boolean("enabled", true);
    return AddUnit(unit, error);
}

bool Manager::ParseScriptUnit(core::StringView path, core::StringView content,
                              core::Text& error) {
    (void)path;
    Unit unit{};
    bool opened = false;
    std::size_t index = 0;
    while (index < content.Size()) {
        std::size_t end = index;
        while (end < content.Size() && content[end] != '\n') ++end;
        core::BasicText<192> line;
        line.Assign(content.Sub(index, end - index));
        line.Trim();
        index = end + 1;
        if (line.Empty() || line[0] == '#') continue;
        if (!opened) {
            const std::size_t space = [&]() {
                for (std::size_t i = 0; i < line.Size(); ++i)
                    if (line[i] == ' ') return i;
                return line.Size();
            }();
            if (space == line.Size()) {
                error.Assign("syntaxe d'unite invalide");
                return false;
            }
            core::BasicText<32> kind;
            kind.Assign(line.View().Sub(0, space));
            if (kind.View() == core::StringView{"service"}) unit.type = UnitType::Service;
            else if (kind.View() == core::StringView{"application"}) unit.type = UnitType::Application;
            else if (kind.View() == core::StringView{"target"}) unit.type = UnitType::Target;
            else { error.Assign("type d'unite inconnu"); return false; }
            std::size_t name_start = space + 1;
            while (name_start < line.Size() && line[name_start] == ' ') ++name_start;
            std::size_t name_end = name_start;
            while (name_end < line.Size() && line[name_end] != '{' &&
                   line[name_end] != ' ') ++name_end;
            for (std::size_t i = 0; i < name_end - name_start && i < sizeof(unit.name) - 1; ++i)
                unit.name[i] = line[name_start + i];
            opened = line[line.Size() - 1] == '{';
            continue;
        }
        if (line[0] == '}') break;
        std::size_t space = 0;
        while (space < line.Size() && line[space] != ' ' && line[space] != '=') ++space;
        core::BasicText<32> key;
        key.Assign(line.View().Sub(0, space));
        std::size_t value_start = space;
        while (value_start < line.Size() &&
               (line[value_start] == ' ' || line[value_start] == '=')) ++value_start;
        core::BasicText<160> value;
        value.Assign(line.View().Sub(value_start, line.Size() - value_start));
        value.Trim();
        if (key.View() == core::StringView{"description"}) {
            for (std::size_t i = 0; i < value.Size() && i < sizeof(unit.description) - 1; ++i)
                unit.description[i] = value[i];
        } else if (key.View() == core::StringView{"exec"}) {
            for (std::size_t i = 0; i < value.Size() && i < sizeof(unit.exec) - 1; ++i)
                unit.exec[i] = value[i];
        } else if (key.View() == core::StringView{"requires"}) {
            for (std::size_t i = 0; i < value.Size() && i < sizeof(unit.require_list) - 1; ++i)
                unit.require_list[i] = value[i];
        } else if (key.View() == core::StringView{"wants"}) {
            for (std::size_t i = 0; i < value.Size() && i < sizeof(unit.wants) - 1; ++i)
                unit.wants[i] = value[i];
        } else if (key.View() == core::StringView{"after"}) {
            for (std::size_t i = 0; i < value.Size() && i < sizeof(unit.after) - 1; ++i)
                unit.after[i] = value[i];
        } else if (key.View() == core::StringView{"restart"}) {
            unit.restart = ParseRestart(value.View());
        } else if (key.View() == core::StringView{"enabled"}) {
            unit.enabled = value.View() != core::StringView{"false"};
        }
    }
    if (unit.name[0] == '\0') {
        error.Assign("unite sans nom");
        return false;
    }
    return AddUnit(unit, error);
}

bool Manager::LoadBuiltins(core::Text& error) {
    (void)error;
    return true;
}

bool Manager::LoadFiles(core::Text& error) {
    m_count = 0;
    for (std::size_t index = 0;; ++index) {
        kernel::sys::DirectoryRecord record;
        const auto listed = kernel::sys::Invoke(
            kernel::sys::Number::DirectoryList,
            kernel::sys::Args::Of(
                reinterpret_cast<std::uintptr_t>("/etc/aura/systemd"),
                sizeof("/etc/aura/systemd") - 1, index,
                reinterpret_cast<std::uintptr_t>(&record)));
        if (!listed.IsOk() || listed.value == 0) break;
        const core::StringView name{record.name};
        if (!name.StartsWith(core::StringView{"."}) &&
            name != core::StringView{".."}) {
            core::BasicText<128> path{"/etc/aura/systemd/"};
            path.Append(name);
            core::BasicText<2048> content;
            if (!ReadFile(path.View(), content)) continue;
            if (name.Size() > 4 &&
                name.Sub(name.Size() - 4, 4) == core::StringView{"json"}) {
                if (!ParseJsonUnit(path.View(), content.View(), error)) return false;
            } else if (name.Size() > 7 &&
                       name.Sub(name.Size() - 7, 7) == core::StringView{"service"}) {
                if (!ParseScriptUnit(path.View(), content.View(), error)) return false;
            }
        }
    }
    if (m_count == 0) {
        for (const DefaultUnit& definition : DEFAULTS) {
            Unit unit{};
            std::size_t length = 0;
            while (definition.name[length] != '\0' && length < sizeof(unit.name) - 1) {
                unit.name[length] = definition.name[length];
                ++length;
            }
            length = 0;
            while (definition.description[length] != '\0' &&
                   length < sizeof(unit.description) - 1) {
                unit.description[length] = definition.description[length];
                ++length;
            }
            length = 0;
            while (definition.exec[length] != '\0' && length < sizeof(unit.exec) - 1) {
                unit.exec[length] = definition.exec[length];
                ++length;
            }
            const auto copy = [](char* destination, std::size_t capacity,
                                 const char* source) {
                std::size_t count = 0;
                while (source[count] != '\0' && count < capacity - 1) {
                    destination[count] = source[count];
                    ++count;
                }
                destination[count] = '\0';
            };
            copy(unit.require_list, sizeof(unit.require_list), definition.require_list);
            copy(unit.wants, sizeof(unit.wants), definition.wants);
            copy(unit.after, sizeof(unit.after), definition.after);
            unit.type = definition.type;
            unit.restart = definition.restart;
            unit.enabled = definition.enabled;
            if (!AddUnit(unit, error)) return false;
        }
    }
    return true;
}

bool Manager::Initialise(core::Text& error) {
    if (m_initialised) return true;
    m_count = 0;
    m_journal_head = 0;
    m_journal_count = 0;
    if (!WriteDefaultFiles(error)) return false;
    if (!LoadFiles(error)) return false;
    m_initialised = true;
    return true;
}

bool Manager::Reload(core::Text& error) {
    struct Saved {
        char name[48]{};
        UnitState state = UnitState::Inactive;
        std::int32_t pid = 0;
        std::uint32_t restarts = 0;
        bool restart_pending = false;
        bool stop_requested = false;
        std::uint64_t restart_at = 0;
    };
    Saved saved[MAX_UNITS]{};
    std::size_t saved_count = 0;
    for (std::size_t index = 0; index < m_count && saved_count < MAX_UNITS; ++index) {
        Saved& entry = saved[saved_count++];
        for (std::size_t part = 0; part < sizeof(entry.name) - 1; ++part) {
            entry.name[part] = m_units[index].name[part];
            if (entry.name[part] == '\0') break;
        }
        entry.state = m_units[index].state;
        entry.pid = m_units[index].pid;
        entry.restarts = m_units[index].restarts;
        entry.restart_pending = m_units[index].restart_pending;
        entry.stop_requested = m_units[index].stop_requested;
        entry.restart_at = m_units[index].restart_at;
    }

    m_count = 0;
    m_initialised = false;
    if (!WriteDefaultFiles(error)) return false;
    if (!LoadFiles(error)) return false;
    for (const Saved& entry : saved) {
        Unit* unit = Find(core::StringView{entry.name});
        if (unit == nullptr) continue;
        unit->state = entry.state;
        unit->pid = entry.pid;
        unit->restarts = entry.restarts;
        unit->restart_pending = entry.restart_pending;
        unit->stop_requested = entry.stop_requested;
        unit->restart_at = entry.restart_at;
    }
    m_initialised = true;
    return true;
}

Unit* Manager::Find(core::StringView name) {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (core::StringView{m_units[index].name} == name) return &m_units[index];
    }
    return nullptr;
}

const Unit* Manager::Find(core::StringView name) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (core::StringView{m_units[index].name} == name) return &m_units[index];
    }
    return nullptr;
}

const Unit* Manager::At(std::size_t index) const {
    return index < m_count ? &m_units[index] : nullptr;
}

const JournalEntry* Manager::JournalAt(std::size_t index) const {
    if (index >= m_journal_count) return nullptr;
    return &m_journal[(m_journal_head + MAX_JOURNAL - m_journal_count + index) % MAX_JOURNAL];
}

void Manager::Log(core::StringView unit, core::StringView message) {
    JournalEntry& entry = m_journal[m_journal_head];
    entry = JournalEntry{};
    entry.timestamp_ms = HAL::Timer::UptimeMs();
    for (std::size_t index = 0; index < unit.Size() && index < sizeof(entry.unit) - 1;
         ++index) entry.unit[index] = unit[index];
    for (std::size_t index = 0;
         index < message.Size() && index < sizeof(entry.message) - 1; ++index) {
        entry.message[index] = message[index];
    }
    m_journal_head = (m_journal_head + 1) % MAX_JOURNAL;
    if (m_journal_count < MAX_JOURNAL) ++m_journal_count;
}

bool Manager::StartDependencies(const Unit& unit, core::Text& error, std::size_t depth) {
    if (depth > 16) {
        error.Assign("cycle de dependances systemd");
        return false;
    }

    // Requires= : le demarrage de la dependance fait partie du contrat.
    std::size_t start = 0;
    while (start <= core::StringView{unit.require_list}.Size()) {
        const core::StringView list{unit.require_list};
        std::size_t end = start;
        while (end < list.Size() && list[end] != ',') ++end;
        core::BasicText<48> name;
        name.Assign(list.Sub(start, end - start));
        name.Trim();
        if (!name.Empty()) {
            Unit* dependency = Find(name.View());
            if (dependency == nullptr) {
                error.Assign("dependance introuvable : ");
                error.Append(name.View());
                return false;
            }
            if (dependency->state != UnitState::Active &&
                !StartInternal(*dependency, error, depth + 1)) {
                return false;
            }
        }
        start = end + 1;
    }

    // Wants= : une dependance absente ou en echec ne fait pas echouer l'unite.
    start = 0;
    while (start <= core::StringView{unit.wants}.Size()) {
        const core::StringView list{unit.wants};
        std::size_t end = start;
        while (end < list.Size() && list[end] != ',') ++end;
        core::BasicText<48> name;
        name.Assign(list.Sub(start, end - start));
        name.Trim();
        if (!name.Empty()) {
            Unit* dependency = Find(name.View());
            if (dependency != nullptr && dependency->enabled &&
                dependency->state != UnitState::Active) {
                core::Text ignored;
                if (!StartInternal(*dependency, ignored, depth + 1)) {
                    Log(dependency->name, "wants ignore : echec du demarrage");
                }
            }
        }
        start = end + 1;
    }

    // After= ne tire pas l'unite : il exprime seulement un ordre entre
    // dependances deja demandees. L'ordre Requires/Wants ci-dessus, puis le
    // lancement de l'unite elle-meme, respecte ce contrat pour les cas simples.
    return true;
}

bool Manager::Launch(Unit& unit, core::Text& error) {
    kernel::proc::Pid pid{};
    if (unit.test_start != nullptr) {
        if (!unit.test_start(unit, unit.test_context)) {
            error.Assign("echec du demarrage de l'unite");
            return false;
        }
        unit.pid = 0;
        unit.state = UnitState::Active;
        unit.stop_requested = false;
        unit.restart_pending = false;
        Log(unit.name, "demarree");
        return true;
    }
    if (unit.type == UnitType::Target) {
        unit.state = UnitState::Active;
        return true;
    }
    if (unit.type == UnitType::Application) {
        if (!app::Launch(core::StringView{unit.exec}, core::StringView{}, pid, error)) {
            return false;
        }
    } else {
        const service::Service service = ServiceFor(core::StringView{unit.exec});
        if (service == service::Service::None ||
            !service::LaunchBackend(service, pid)) {
            error.Assign("executable de service inconnu");
            return false;
        }
    }
    core::BasicText<64> started;
    started.Append("init: ");
    started.Append(unit.name);
    started.Append(" demarre\n");
    kernel::sys::Log(started.View().Data(), started.View().Size());
    unit.pid = static_cast<std::int32_t>(pid.Value());
    unit.state = UnitState::Active;
    unit.stop_requested = false;
    unit.restart_pending = false;
    Log(unit.name, "demarree");
    return true;
}

bool Manager::StartInternal(Unit& unit, core::Text& error, std::size_t depth) {
    if (unit.state == UnitState::Active || unit.state == UnitState::Activating) {
        return true;
    }
    unit.state = UnitState::Activating;
    if (!StartDependencies(unit, error, depth)) {
        unit.state = UnitState::Failed;
        return false;
    }
    if (!Launch(unit, error)) {
        unit.state = UnitState::Failed;
        Log(unit.name, error.View());
        return false;
    }
    return true;
}

bool Manager::Start(core::StringView name, core::Text& error) {
    Unit* unit = Find(name);
    if (unit == nullptr) {
        error.Assign("unite inconnue : ");
        error.Append(name);
        return false;
    }
    return StartInternal(*unit, error, 0);
}

bool Manager::StartTarget(core::StringView name, core::Text& error) {
    Unit* target = Find(name);
    if (target == nullptr || target->type != UnitType::Target) {
        error.Assign("cible inconnue : ");
        error.Append(name);
        return false;
    }
    return StartInternal(*target, error, 0);
}

void Manager::StopInternal(Unit& unit, bool restart) {
    unit.stop_requested = true;
    unit.restart_pending = restart;
    if (unit.type == UnitType::Target) {
        unit.state = UnitState::Inactive;
        return;
    }
    kernel::proc::Process* process = kernel::proc::Processes().Find(
        kernel::proc::Pid{static_cast<kernel::proc::Pid::ValueType>(unit.pid)});
    if (process != nullptr) {
        process->RequestStop();
        unit.state = UnitState::Deactivating;
        Log(unit.name, "arret demande");
    } else {
        unit.state = UnitState::Inactive;
        unit.pid = 0;
    }
}

bool Manager::Stop(core::StringView name, core::Text& error) {
    Unit* unit = Find(name);
    if (unit == nullptr) {
        error.Assign("unite inconnue : ");
        error.Append(name);
        return false;
    }
    StopInternal(*unit, false);
    return true;
}

bool Manager::Restart(core::StringView name, core::Text& error) {
    Unit* unit = Find(name);
    if (unit == nullptr) {
        error.Assign("unite inconnue : ");
        error.Append(name);
        return false;
    }
    kernel::proc::Process* process = kernel::proc::Processes().Find(
        kernel::proc::Pid{static_cast<kernel::proc::Pid::ValueType>(unit->pid)});
    if (process == nullptr) {
        unit->state = UnitState::Inactive;
        unit->pid = 0;
        unit->restart_pending = false;
        unit->stop_requested = false;
        return StartInternal(*unit, error, 0);
    }
    StopInternal(*unit, true);
    return true;
}

void Manager::MarkFailed(Unit& unit, core::StringView reason) {
    unit.state = UnitState::Failed;
    unit.pid = 0;
    Log(unit.name, reason);
}

void Manager::Poll() {
    const std::uint64_t now = HAL::Timer::UptimeMs();
    for (std::size_t index = 0; index < m_count; ++index) {
        Unit& unit = m_units[index];
        if (unit.type == UnitType::Target) continue;
        if (unit.state == UnitState::Active || unit.state == UnitState::Deactivating) {
            kernel::proc::Process* process = kernel::proc::Processes().Find(
                kernel::proc::Pid{static_cast<kernel::proc::Pid::ValueType>(unit.pid)});
            const bool gone = process == nullptr ||
                              process->State() == kernel::proc::ProcessState::Exited ||
                              process->State() == kernel::proc::ProcessState::Failed;
            if (!gone) continue;
            if (unit.state == UnitState::Deactivating || unit.stop_requested) {
                unit.pid = 0;
                if (unit.restart_pending) {
                    unit.restart_pending = false;
                    unit.stop_requested = false;
                    unit.state = UnitState::Activating;
                    unit.restart_at = now + 250;
                } else {
                    unit.state = UnitState::Inactive;
                    unit.stop_requested = false;
                    Log(unit.name, "arretee");
                }
            } else {
                const bool abnormal =
                    process == nullptr ||
                    process->State() == kernel::proc::ProcessState::Failed ||
                    process->ExitCode() != 0;
                if (!abnormal) {
                    unit.state = UnitState::Inactive;
                    unit.pid = 0;
                    Log(unit.name, "terminee");
                } else {
                    MarkFailed(unit, "processus termine");
                    if (unit.restart != RestartPolicy::Never) {
                        unit.restart_pending = true;
                        unit.state = UnitState::Activating;
                        unit.restart_at = now + 500;
                        ++unit.restarts;
                    }
                }
            }
        }
        if (unit.state == UnitState::Activating && unit.restart_pending &&
            now >= unit.restart_at) {
            core::Text error;
            unit.restart_pending = false;
            if (!Launch(unit, error)) {
                MarkFailed(unit, error.View());
            }
        }
    }
}

void Manager::ClearForTest() {
    m_count = 0;
    m_journal_head = 0;
    m_journal_count = 0;
    m_initialised = false;
}

bool Manager::AddTestUnit(core::StringView name, core::StringView require_list,
                          core::StringView wants, core::StringView after,
                          TestStart start, void* context) {
    Unit unit{};
    const auto copy = [](char* destination, std::size_t capacity,
                         core::StringView source) {
        const std::size_t length = source.Size() < capacity - 1 ? source.Size()
                                                                 : capacity - 1;
        for (std::size_t index = 0; index < length; ++index)
            destination[index] = source[index];
        destination[length] = '\0';
    };
    copy(unit.name, sizeof(unit.name), name);
    copy(unit.description, sizeof(unit.description), "test");
    copy(unit.require_list, sizeof(unit.require_list), require_list);
    copy(unit.wants, sizeof(unit.wants), wants);
    copy(unit.after, sizeof(unit.after), after);
    unit.type = UnitType::Service;
    unit.enabled = true;
    unit.test_start = start;
    unit.test_context = context;
    core::Text error;
    return AddUnit(unit, error);
}

bool Manager::AddUnitTextForTest(core::StringView content, bool script,
                                 core::Text& error) {
    if (script) return ParseScriptUnit(core::StringView{"test.service"}, content, error);
    return ParseJsonUnit(core::StringView{"test.json"}, content, error);
}

void Manager::Run(kernel::proc::Process& process) {
    core::Text error;
    if (!Initialise(error)) {
        Log("init", error.View());
        kernel::sys::Log("init: initialisation echouee\n",
                         sizeof("init: initialisation echouee\n") - 1);
    } else {
        kernel::sys::Log("init: unites chargees\n",
                         sizeof("init: unites chargees\n") - 1);
    }
    if (!StartTarget(m_default_target, error)) {
        Log("init", error.View());
        kernel::sys::Log("init: cible par defaut echouee\n",
                         sizeof("init: cible par defaut echouee\n") - 1);
    } else {
        kernel::sys::Log("init: default.target actif\n",
                         sizeof("init: default.target actif\n") - 1);
    }
    while (!process.StopRequested()) {
        Poll();
        kernel::proc::Message message;
        while (process.Box().TryReceive(message)) {
            if (message.kind != kernel::proc::MessageKind::Command) continue;
            core::BasicText<256> command;
            command.Assign(core::StringView{message.text});
            std::size_t space = 0;
            while (space < command.Size() && command[space] != ' ') ++space;
            core::BasicText<32> action_text;
            action_text.Assign(command.View().Sub(0, space));
            core::BasicText<64> unit_text;
            if (space < command.Size()) {
                unit_text.Assign(command.View().Sub(space + 1, command.Size() - space - 1));
                unit_text.Trim();
            }
            core::Text response;
            const core::StringView action = action_text.View();
            if (action == core::StringView{"start"}) {
                (void)Start(unit_text.View(), response);
            } else if (action == core::StringView{"stop"}) {
                (void)Stop(unit_text.View(), response);
            } else if (action == core::StringView{"restart"}) {
                (void)Restart(unit_text.View(), response);
            } else if (action == core::StringView{"reload"}) {
                (void)Reload(response);
            } else if (action == core::StringView{"status"}) {
                const Unit* unit = Find(unit_text.View());
                if (unit == nullptr) response.Assign("unite introuvable");
                else {
                    response.Append(unit->name);
                    response.Append(" : ");
                    response.Append(Describe(unit->state));
                    response.Append(" (");
                    response.Append(Describe(unit->type));
                    response.Append(")");
                }
            } else if (action == core::StringView{"list"}) {
                for (std::size_t index = 0; index < m_count; ++index) {
                    response.Append(m_units[index].name);
                    response.Append(" ");
                    response.Append(Describe(m_units[index].state));
                    response.Append('\n');
                }
            } else if (action == core::StringView{"journal"}) {
                const std::size_t start = m_journal_count > 12 ? m_journal_count - 12 : 0;
                for (std::size_t index = start; index < m_journal_count; ++index) {
                    const JournalEntry* entry = JournalAt(index);
                    if (entry == nullptr) continue;
                    response.Append(entry->unit);
                    response.Append(": ");
                    response.Append(entry->message);
                    response.Append('\n');
                }
            } else {
                response.Assign("commande inconnue");
            }
            kernel::proc::Message reply;
            reply.kind = kernel::proc::MessageKind::Response;
            reply.sender = process.Id();
            reply.SetText(response.CStr());
            (void)kernel::proc::Processes().Send(message.sender, reply);
        }
        (void)kernel::sys::Sleep(100);
    }
    kernel::sched::Exit();
}

bool Boot(core::Text& error) {
    if (g_init_pid.IsValid() && kernel::proc::Processes().Find(g_init_pid) != nullptr) {
        return true;
    }
    kernel::proc::Process* process = kernel::proc::Processes().Start(
        "init", [](kernel::proc::Process& current, void*) {
            Instance().Run(current);
            kernel::sched::Exit();
        }, nullptr, kernel::sched::PRIORITY_NORMAL);
    if (process == nullptr) {
        error.Assign("lancement du processus init impossible");
        return false;
    }
    g_init_pid = process->Id();
    return true;
}

} /* namespace aura::systemd */
