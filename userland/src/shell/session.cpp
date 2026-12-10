#include "shell/session.hpp"

namespace aura::shell {

Session::~Session() {
    // L'interpreteur appartient au service quand il a ete attache par
    // `InitialiseWith` ; il ne doit pas etre libere ici.
    m_interpreter = nullptr;
}

bool Session::InitialiseWith(lang::ShellHost* host, lang::Interpreter& interpreter) {
    m_interpreter = &interpreter;
    m_interpreter->SetHost(host);
    m_cwd.Assign("/");
    m_history_count = 0;
    m_clear_requested = false;
    m_exit_requested = false;
    return true;
}

bool Session::Initialise(lang::ShellHost* host) {
    if (m_interpreter != nullptr) {
        m_interpreter->SetHost(host);
        return true;
    }
    m_interpreter = new lang::Interpreter();
    if (m_interpreter == nullptr) {
        return false;
    }
    m_interpreter->SetHost(host);
    m_cwd.Assign("/");
    m_history_count = 0;
    m_clear_requested = false;
    m_exit_requested = false;
    return true;
}

bool Session::ExecuteLine(core::StringView line, core::Text& output) {
    output.Clear();
    if (m_interpreter == nullptr) {
        output.Append("shell non initialise\n");
        return false;
    }

    core::BasicText<256> trimmed;
    trimmed.Assign(line);
    trimmed.Trim();
    if (trimmed.Empty()) {
        return true;
    }
    AddHistory(trimmed.View());

    core::Text error;
    const bool ok = m_interpreter->Execute(trimmed.View(), output, error);
    if (!ok) {
        output.Append("erreur: ");
        output.Append(error.View());
        output.Append('\n');
        return false;
    }

    if (output.Empty()) {
        const lang::Value result = m_interpreter->LastResult();
        if (!result.IsNil()) {
            core::BasicText<256> description;
            (void)lang::Describe(m_interpreter->Arena(),
                                 m_interpreter->Names(), result, description);
            output.Append(description.View());
            output.Append('\n');
        }
    }
    return true;
}

void Session::Reset() {
    if (m_interpreter != nullptr) {
        m_interpreter->Reset();
    }
    m_cwd.Assign("/");
    m_history_count = 0;
    m_clear_requested = false;
    m_exit_requested = false;
}

void Session::SetWorkingDirectory(core::StringView path) {
    m_cwd.Assign(path.Empty() ? core::StringView{"/"} : path);
}

void Session::AddHistory(core::StringView line) {
    if (m_history_count < 16) {
        m_history[m_history_count++].Assign(line);
        return;
    }
    for (std::size_t index = 1; index < 16; ++index) {
        m_history[index - 1].Assign(m_history[index].View());
    }
    m_history[15].Assign(line);
}

core::StringView Session::HistoryAt(std::size_t index) const {
    return index < m_history_count ? m_history[index].View() : core::StringView{};
}

} /* namespace aura::shell */
