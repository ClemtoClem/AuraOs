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

#include "lib/text.hpp"
#include "proc/message.hpp"
#include "security/accounts.hpp"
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
        /// Emetteur de la commande en cours : c'est lui qu'on interroge pour
        /// un mot de passe, s'il est interactif (terminal).
        void SetRequester(aura::kernel::proc::Pid pid, bool interactive) {
            m_requester = pid;
            m_interactive = interactive;
        }

        /// Delai d'une saisie de mot de passe, et nombre d'essais.
        static constexpr std::uint64_t SECRET_TIMEOUT_MS = 60 * 1000;
        static constexpr std::size_t AUTH_ATTEMPTS = 3;
        [[nodiscard]] shell::Session* GetSession() const { return m_session; }

        bool Call(shell::lang::NativeNamespace ns, aura::kernel::lib::StringView method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena,
                  shell::lang::Value& result,
                  aura::kernel::lib::Text& error) override;

        /// Terminal interactif : lui demande d'ouvrir le navigateur d'aide.
        bool OpenHelp(aura::kernel::lib::StringView topic) override;
        /// `run(chemin)` : chemin relatif au repertoire courant.
        bool ReadScript(aura::kernel::lib::StringView path, aura::kernel::lib::String& source,
                        aura::kernel::lib::Text& error) override;
        /// `compile(source, "x.auc")` : ecrit le fichier compile.
        bool WriteFile(aura::kernel::lib::StringView path, aura::kernel::lib::StringView bytes,
                       aura::kernel::lib::Text& error) override;

    private:
        bool System(const aura::kernel::lib::StringView& method,
                    const shell::lang::Value* arguments, std::size_t count,
                    shell::lang::ValueArena& arena, shell::lang::Value& result,
                    aura::kernel::lib::Text& error);
        bool Memory(const aura::kernel::lib::StringView& method,
                    const shell::lang::Value* arguments, std::size_t count,
                    shell::lang::ValueArena& arena, shell::lang::Value& result,
                    aura::kernel::lib::Text& error);
        bool File(const aura::kernel::lib::StringView& method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena, shell::lang::Value& result,
                  aura::kernel::lib::Text& error);
        bool Directory(const aura::kernel::lib::StringView& method,
                       const shell::lang::Value* arguments, std::size_t count,
                       shell::lang::ValueArena& arena, shell::lang::Value& result,
                       aura::kernel::lib::Text& error);
        bool Device(const aura::kernel::lib::StringView& method,
                    const shell::lang::Value* arguments, std::size_t count,
                    shell::lang::ValueArena& arena, shell::lang::Value& result,
                    aura::kernel::lib::Text& error);
        bool Driver(const aura::kernel::lib::StringView& method,
                    const shell::lang::Value* arguments, std::size_t count,
                    shell::lang::ValueArena& arena, shell::lang::Value& result,
                    aura::kernel::lib::Text& error);
        bool Disk(const aura::kernel::lib::StringView& method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena, shell::lang::Value& result,
                  aura::kernel::lib::Text& error);
        bool Task(const aura::kernel::lib::StringView& method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena, shell::lang::Value& result,
                  aura::kernel::lib::Text& error);
        bool User(const aura::kernel::lib::StringView& method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena, shell::lang::Value& result,
                  aura::kernel::lib::Text& error);
        bool Shell(const aura::kernel::lib::StringView& method,
                   const shell::lang::Value* arguments, std::size_t count,
                   shell::lang::ValueArena& arena, shell::lang::Value& result,
                   aura::kernel::lib::Text& error);
        bool Mouse(const aura::kernel::lib::StringView& method,
                   const shell::lang::Value* arguments, std::size_t count,
                   shell::lang::ValueArena& arena, shell::lang::Value& result,
                   aura::kernel::lib::Text& error);
        bool Date(const aura::kernel::lib::StringView& method,
                  const shell::lang::Value* arguments, std::size_t count,
                  shell::lang::ValueArena& arena, shell::lang::Value& result,
                  aura::kernel::lib::Text& error);
        bool Service(const aura::kernel::lib::StringView& method,
                     const shell::lang::Value* arguments, std::size_t count,
                     shell::lang::ValueArena& arena, shell::lang::Value& result,
                     aura::kernel::lib::Text& error);
        bool App(const aura::kernel::lib::StringView& method,
                 const shell::lang::Value* arguments, std::size_t count,
                 shell::lang::ValueArena& arena, shell::lang::Value& result,
                 aura::kernel::lib::Text& error);
        bool History(const aura::kernel::lib::StringView& method,
                     const shell::lang::Value* arguments, std::size_t count,
                     shell::lang::ValueArena& arena, shell::lang::Value& result,
                     aura::kernel::lib::Text& error);
        bool Display(const aura::kernel::lib::StringView& method,
                     const shell::lang::Value* arguments, std::size_t count,
                     shell::lang::ValueArena& arena, shell::lang::Value& result,
                     aura::kernel::lib::Text& error);

        enum class SecretResult : std::uint8_t { Ok, Cancelled, Timeout, Unavailable };

        /**
         * @brief Exige le droit `permission` pour `action` (sudo / polkit).
         *
         * Une autorisation valide (5 minutes, meme utilisateur de session)
         * suffit. Sinon, depuis un terminal : si la session a le droit, son
         * propre mot de passe est demande ; sinon celui d'un compte qui l'a
         * (administrateur, co-administrateur). Trois essais, 60 s chacun.
         * Hors terminal (script, autre service) : refus explique.
         */
        bool Authorize(security::Permission permission, aura::kernel::lib::StringView action,
                       aura::kernel::lib::Text& error);
        /// Invite masquee dans le terminal emetteur ; `secret` est a effacer.
        SecretResult AskSecret(aura::kernel::lib::StringView prompt, aura::kernel::lib::BasicText<128>& secret);
        /// Ligne d'information immediate (pas la reponse finale).
        void Notice(aura::kernel::lib::StringView text);
        /// Chemins systeme : ecrire sous /etc ou /dev, lire la base des comptes.
        [[nodiscard]] static bool IsSystemPath(aura::kernel::lib::StringView path);
        [[nodiscard]] static bool IsAccountsPath(aura::kernel::lib::StringView path);
        bool Resolve(aura::kernel::lib::StringView path, aura::kernel::lib::BasicText<256>& absolute) const;
        bool Argument(const shell::lang::ValueArena& arena,
                      const shell::lang::Value* arguments,
                      std::size_t count, std::size_t index,
                      aura::kernel::lib::StringView& value) const;

        shell::Session* m_session = nullptr;
        aura::kernel::proc::Pid m_requester{};
        bool m_interactive = false;
        /// Autorisation en cache et utilisateur de session qui l'a obtenue.
        security::Grant m_grant{};
        char m_grant_user[security::NAME_CAPACITY]{};
        aura::kernel::lib::BasicText<256> m_cwd{"/"};
        char m_io[4096]{};
    };

} /* namespace aura::runtime */
