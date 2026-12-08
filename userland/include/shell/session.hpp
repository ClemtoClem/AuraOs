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

#include "core/text.hpp"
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
         * @returns `false` si l'analyse ou l'execution a echoue ; `output`
         *          contient alors le diagnostic.
         */
        bool ExecuteLine(core::StringView line, core::Text& output);

        void Reset();
        void SetWorkingDirectory(core::StringView path);
        [[nodiscard]] core::StringView WorkingDirectory() const { return m_cwd.View(); }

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

        void AddHistory(core::StringView line);
        [[nodiscard]] core::StringView HistoryAt(std::size_t index) const;
        [[nodiscard]] std::size_t HistoryCount() const { return m_history_count; }

    private:
        lang::Interpreter* m_interpreter = nullptr;
        core::BasicText<256> m_cwd{"/"};
        core::BasicText<192> m_history[16]{};
        std::size_t m_history_count = 0;
        bool m_clear_requested = false;
        bool m_exit_requested = false;
    };

} /* namespace aura::shell */
