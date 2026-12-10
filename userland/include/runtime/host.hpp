#pragma once

/**
 * @file host.hpp
 * @brief Liaison entre le langage et le systeme.
 *
 * Le langage ne connait aucune primitive noyau : il appelle des methodes de
 * namespace. Cet hote les implemente en passant par la table d'appels systeme
 * du noyau, jamais par un acces direct au VFS ou au registre de peripheriques.
 */

#include <cstddef>
#include <cstdint>

#include "core/text.hpp"
#include "shell/lang/interpreter.hpp"
#include "shell/lang/value.hpp"

namespace aura::shell {
    class Session;
}

namespace aura::runtime {

    class RuntimeHost final : public shell::lang::ShellHost {
    public:
        RuntimeHost() = default;

        void SetSession(shell::Session* session) { m_session = session; }
        [[nodiscard]] shell::Session* GetSession() const { return m_session; }

        bool Call(shell::lang::NativeNamespace ns, core::StringView method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena,
                  shell::lang::Value& result,
                  core::Text& error) override;

    private:
        bool System(const core::StringView& method,
                    const shell::lang::Value* arguments, std::size_t count,
                    shell::lang::ValueArena& arena, shell::lang::Value& result,
                    core::Text& error);
        bool Memory(const core::StringView& method,
                    const shell::lang::Value* arguments, std::size_t count,
                    shell::lang::ValueArena& arena, shell::lang::Value& result,
                    core::Text& error);
        bool File(const core::StringView& method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena, shell::lang::Value& result,
                  core::Text& error);
        bool Directory(const core::StringView& method,
                       const shell::lang::Value* arguments, std::size_t count,
                       shell::lang::ValueArena& arena, shell::lang::Value& result,
                       core::Text& error);
        bool Device(const core::StringView& method,
                    const shell::lang::Value* arguments, std::size_t count,
                    shell::lang::ValueArena& arena, shell::lang::Value& result,
                    core::Text& error);
        bool Driver(const core::StringView& method,
                    const shell::lang::Value* arguments, std::size_t count,
                    shell::lang::ValueArena& arena, shell::lang::Value& result,
                    core::Text& error);
        bool Disk(const core::StringView& method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena, shell::lang::Value& result,
                  core::Text& error);
        bool Task(const core::StringView& method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena, shell::lang::Value& result,
                  core::Text& error);
        bool User(const core::StringView& method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena, shell::lang::Value& result,
                  core::Text& error);
        bool Shell(const core::StringView& method,
                   const shell::lang::Value* arguments, std::size_t count,
                   shell::lang::ValueArena& arena, shell::lang::Value& result,
                   core::Text& error);
        bool Mouse(const core::StringView& method,
                   const shell::lang::Value* arguments, std::size_t count,
                   shell::lang::ValueArena& arena, shell::lang::Value& result,
                   core::Text& error);
        bool Date(const core::StringView& method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena, shell::lang::Value& result,
                  core::Text& error);
        bool Service(const core::StringView& method,
                     const shell::lang::Value* arguments, std::size_t count,
                     shell::lang::ValueArena& arena, shell::lang::Value& result,
                     core::Text& error);
        bool App(const core::StringView& method,
                 const shell::lang::Value* arguments, std::size_t count,
                 shell::lang::ValueArena& arena, shell::lang::Value& result,
                 core::Text& error);
        bool Display(const core::StringView& method,
                     const shell::lang::Value* arguments, std::size_t count,
                     shell::lang::ValueArena& arena, shell::lang::Value& result,
                     core::Text& error);

        bool Resolve(core::StringView path, core::BasicText<256>& absolute) const;
        bool Argument(const shell::lang::ValueArena& arena,
                      const shell::lang::Value* arguments,
                      std::size_t count, std::size_t index,
                      core::StringView& value) const;

        shell::Session* m_session = nullptr;
        core::BasicText<256> m_cwd{"/"};
        char m_io[4096]{};
    };

} /* namespace aura::runtime */
