#include "systemd/client.hpp"

#include "hal/timer.hpp"
#include "proc/process.hpp"
#include "sched/runtime.hpp"
#include "systemd/manager.hpp"

namespace aura::systemd {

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

bool ParseAction(core::StringView text, Action& action) {
    if (text == core::StringView{"start"}) { action = Action::Start; return true; }
    if (text == core::StringView{"stop"}) { action = Action::Stop; return true; }
    if (text == core::StringView{"restart"}) { action = Action::Restart; return true; }
    if (text == core::StringView{"status"}) { action = Action::Status; return true; }
    if (text == core::StringView{"list"}) { action = Action::List; return true; }
    if (text == core::StringView{"journal"}) { action = Action::Journal; return true; }
    if (text == core::StringView{"reload"}) { action = Action::Reload; return true; }
    return false;
}

bool Call(Action action, core::StringView unit, core::Text& response,
          std::uint64_t timeout_ms) {
    response.Clear();
    const kernel::proc::Pid init = InitPid();
    kernel::proc::Process* self = kernel::proc::Processes().Current();
    if (!init.IsValid() || self == nullptr) {
        response.Assign("init indisponible");
        return false;
    }

    kernel::proc::Message request;
    request.kind = kernel::proc::MessageKind::Command;
    core::BasicText<200> text;
    text.Append(ActionName(action));
    if (!unit.Empty()) {
        text.Append(' ');
        text.Append(unit);
    }
    request.SetText(text.CStr());
    if (!kernel::proc::Processes().Send(init, request)) {
        response.Assign("envoi a init impossible");
        return false;
    }

    const std::uint64_t start = HAL::Timer::UptimeMs();
    for (;;) {
        kernel::proc::Message reply;
        if (self->Box().TryReceive(reply) &&
            reply.kind == kernel::proc::MessageKind::Response) {
            response.Assign(core::StringView{reply.text});
            return true;
        }
        if (HAL::Timer::UptimeMs() - start >= timeout_ms) {
            response.Assign("init ne repond pas");
            return false;
        }
        (void)kernel::sched::Yield();
    }
}

} /* namespace aura::systemd */
