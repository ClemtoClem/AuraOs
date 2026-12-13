#pragma once

/**
 * @file session.hpp
 * @brief Une session de shell : interpreteur, repertoire courant, drapeaux.
 *
 * Le service de shell possede une session. L'interface graphique ne l'appelle
 * jamais directement : elle envoie une ligne par IPC et recoit le resultat.
 * C'est ce qui permet a une commande lente de ne pas figer le compositeur.
 */

#include <cstddef>
#include <cstdint>

#include "lib/string.hpp"
#include "lib/text.hpp"
#include "shell/lang/interpreter.hpp"

namespace aura::shell {

    class Session {
    public:
        Session() = default;
        ~Session();

        Session(const Session&) = delete;
        Session& operator=(const Session&) = delete;

        bool Initialise(lang::ShellHost* host);
        /// Attache un interpreteur deja construit (stockage statique du service).
        bool InitialiseWith(lang::ShellHost* host, lang::Interpreter& interpreter);
        [[nodiscard]] bool Ready() const { return m_interpreter != nullptr; }

        /**
         * @brief Execute une ligne et produit sa sortie.
         * La ligne n'a pas de longueur imposee (plusieurs lignes, script
         * colle) ; seule la sortie est bornee par `Text`.
         * @returns `false` si l'analyse ou l'execution a echoue ; `output`
         *          contient alors le diagnostic.
         */
        bool ExecuteLine(aura::kernel::lib::StringView line, aura::kernel::lib::String& output);

        void Reset();
        void SetWorkingDirectory(aura::kernel::lib::StringView path);
        [[nodiscard]] aura::kernel::lib::StringView WorkingDirectory() const { return m_cwd.View(); }

        [[nodiscard]] lang::Interpreter* Interpreter() { return m_interpreter; }
        [[nodiscard]] const lang::Interpreter* Interpreter() const { return m_interpreter; }

        void RequestClear() { m_clear_requested = true; }
        [[nodiscard]] bool ConsumeClear() {
            const bool value = m_clear_requested;
            m_clear_requested = false;
            return value;
        }
        void RequestExit() { m_exit_requested = true; }
        [[nodiscard]] bool ExitRequested() const { return m_exit_requested; }

        /**
         * @brief Publie variables, fonctions, classes et repertoire courant
         *        (runtime::ShellSymbols) pour la completion du terminal.
         *
         * L'historique, lui, appartient au terminal qui l'alimente : une
         * commande lancee par un autre service n'y a pas sa place.
         */
        void PublishSymbols() const;

        static constexpr std::size_t NO_ERROR = ~static_cast<std::size_t>(0);
        /// Debut du diagnostic dans la sortie du dernier `ExecuteLine`, ou
        /// `NO_ERROR` : le terminal l'affiche en rouge.
        [[nodiscard]] std::size_t ErrorOffset() const { return m_error_offset; }

    private:
        lang::Interpreter* m_interpreter = nullptr;
        aura::kernel::lib::BasicText<256> m_cwd{"/"};
        std::size_t m_error_offset = NO_ERROR;
        bool m_clear_requested = false;
        bool m_exit_requested = false;
    };

} /* namespace aura::shell */
