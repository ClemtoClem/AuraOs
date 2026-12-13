#include "shell/session.hpp"

#include "runtime/shell_state.hpp"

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
    m_clear_requested = false;
    m_exit_requested = false;
    return true;
}

bool Session::ExecuteLine(aura::kernel::lib::StringView line, aura::kernel::lib::String& output) {
    output.Clear();
    m_error_offset = NO_ERROR;
    if (m_interpreter == nullptr) {
        m_error_offset = 0;
        output.Append("shell non initialise\n");
        return false;
    }

    // Blancs de tete et de fin ignores, sans copie ni limite de longueur.
    std::size_t first = 0;
    std::size_t last = line.Size();
    const auto blank = [](char character) {
        return character == ' ' || character == '\t' || character == '\n' || character == '\r';
    };
    while (first < last && blank(line[first])) ++first;
    while (last > first && blank(line[last - 1])) --last;
    const aura::kernel::lib::StringView trimmed = line.Sub(first, last - first);
    if (trimmed.Empty()) {
        return true;
    }

    aura::kernel::lib::Text error;
    const bool ok = m_interpreter->Execute(trimmed, output, error);
    PublishSymbols();
    // Avertissements de l'analyse statique : avant la sortie du script.
    const aura::kernel::lib::String& warnings = m_interpreter->Warnings();
    if (!warnings.IsEmpty()) {
        aura::kernel::lib::String combined;
        combined.Append(warnings.View());
        combined.Append(output.View());
        output = static_cast<aura::kernel::lib::String&&>(combined);
    }
    if (!ok) {
        if (!output.IsEmpty() && output[output.GetLength() - 1] != '\n') output.PushBack('\n');
        m_error_offset = output.GetLength();
        output.Append("erreur: ");
        output.Append(error.View());
        output.PushBack('\n');
        return false;
    }

    if (output.GetLength() == warnings.GetLength()) {
        const lang::Value result = m_interpreter->LastResult();
        if (!result.IsNil()) {
            aura::kernel::lib::BasicText<256> description;
            (void)lang::Describe(m_interpreter->Arena(),
                                 m_interpreter->Names(), result, description);
            output.Append(description.View());
            output.PushBack('\n');
        }
    }
    return true;
}

void Session::Reset() {
    if (m_interpreter != nullptr) {
        m_interpreter->Reset();
    }
    m_cwd.Assign("/");
    m_clear_requested = false;
    m_exit_requested = false;
}

void Session::SetWorkingDirectory(aura::kernel::lib::StringView path) {
    m_cwd.Assign(path.Empty() ? aura::kernel::lib::StringView{"/"} : path);
}

void Session::PublishSymbols() const {
    runtime::ShellSymbols& symbols = runtime::ShellSymbols::Shared();
    symbols.SetWorkingDirectory(m_cwd.View());
    if (m_interpreter == nullptr) return;
    symbols.Begin();
    m_interpreter->ForEachSymbol(
        [](void* context, aura::kernel::lib::StringView name, lang::Interpreter::SymbolKind kind) {
            auto* target = static_cast<runtime::ShellSymbols*>(context);
            runtime::SymbolKind published = runtime::SymbolKind::Variable;
            if (kind == lang::Interpreter::SymbolKind::Function) published = runtime::SymbolKind::Function;
            if (kind == lang::Interpreter::SymbolKind::Class) published = runtime::SymbolKind::Class;
            target->Add(name, published);
        },
        &symbols);
    symbols.Commit();
}

} /* namespace aura::shell */
