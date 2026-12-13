#include "supervisor/client.hpp"

#include "hal/timer.hpp"
#include "proc/process.hpp"
#include "sched/runtime.hpp"
#include "supervisor/manager.hpp"

namespace aura::supervisor {

const char* ActionName(Action action) {
    switch (action) {
    case Action::Start: return "start";
    case Action::Stop: return "stop";
    case Action::Restart: return "restart";
    case Action::Status: return "status";
    case Action::List: return "list";
    case Action::Journal: return "journal";
    case Action::Reload: return "reload";
    }
    return "?";
}

bool ParseAction(aura::kernel::lib::StringView text, Action& action) {
    if (text == aura::kernel::lib::StringView{"start"}) { action = Action::Start; return true; }
    if (text == aura::kernel::lib::StringView{"stop"}) { action = Action::Stop; return true; }
    if (text == aura::kernel::lib::StringView{"restart"}) { action = Action::Restart; return true; }
    if (text == aura::kernel::lib::StringView{"status"}) { action = Action::Status; return true; }
    if (text == aura::kernel::lib::StringView{"list"}) { action = Action::List; return true; }
    if (text == aura::kernel::lib::StringView{"journal"}) { action = Action::Journal; return true; }
    if (text == aura::kernel::lib::StringView{"reload"}) { action = Action::Reload; return true; }
    return false;
}

bool Call(Action action, aura::kernel::lib::StringView unit, aura::kernel::lib::Text& response,
          std::uint64_t timeout_ms) {
    response.Clear();
    const aura::kernel::proc::Pid init = InitPid();
    aura::kernel::proc::Process* self = aura::kernel::proc::Processes().Current();
    if (!init.IsValid() || self == nullptr) {
        response.Assign("init indisponible");
        return false;
    }

    aura::kernel::proc::Message request;
    request.kind = aura::kernel::proc::MessageKind::Command;
    aura::kernel::lib::BasicText<200> text;
    text.Append(ActionName(action));
    if (!unit.Empty()) {
        text.Append(' ');
        text.Append(unit);
    }
    request.SetText(text.CStr());
    if (!aura::kernel::proc::Processes().Send(init, request)) {
        response.Assign("envoi a init impossible");
        return false;
    }

    const std::uint64_t start = HAL::Timer::UptimeMs();
    for (;;) {
        aura::kernel::proc::Message reply;
        if (self->Box().TryReceive(reply) &&
            reply.kind == aura::kernel::proc::MessageKind::Response) {
            response.Assign(aura::kernel::lib::StringView{reply.text});
            return true;
        }
        if (HAL::Timer::UptimeMs() - start >= timeout_ms) {
            response.Assign("init ne repond pas");
            return false;
        }
        (void)aura::kernel::sched::Yield();
    }
}

} /* namespace aura::supervisor */
