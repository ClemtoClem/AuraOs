#pragma once

/**
 * @file manager.hpp
 * @brief Init et gestionnaire d'unites de type systemd.
 *
 * Le gestionnaire est execute dans le processus `init`, seul a modifier la
 * table des unites. Les clients (shell, gestionnaire de taches) lui envoient
 * des commandes par boite aux lettres, ce qui evite tout verrou partage entre
 * services. Les tests peuvent appeler directement les methodes avant le boot.
 */

#include <cstddef>
#include <cstdint>

#include "core/text.hpp"
#include "proc/message.hpp"
#include "proc/process.hpp"
#include "systemd/unit.hpp"

namespace aura::systemd {

    class Manager {
    public:
        static constexpr std::size_t MAX_UNITS = 32;
        static constexpr std::size_t MAX_JOURNAL = 64;

        Manager() = default;
        Manager(const Manager&) = delete;
        Manager& operator=(const Manager&) = delete;

        /// Charge /etc/aura/systemd, en creant les fichiers par defaut si besoin.
        bool Initialise(core::Text& error);

        /// Recharge les fichiers de configuration sans toucher aux processus actifs.
        bool Reload(core::Text& error);

        bool Start(core::StringView name, core::Text& error);
        bool Stop(core::StringView name, core::Text& error);
        bool Restart(core::StringView name, core::Text& error);
        bool StartTarget(core::StringView name, core::Text& error);

        /// Surveille les processus, applique les redemarrages et l'ordre.
        void Poll();

        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] const Unit* At(std::size_t index) const;
        [[nodiscard]] Unit* Find(core::StringView name);
        [[nodiscard]] const Unit* Find(core::StringView name) const;
        [[nodiscard]] const char* DefaultTarget() const { return m_default_target; }

        [[nodiscard]] std::size_t JournalCount() const { return m_journal_count; }
        [[nodiscard]] const JournalEntry* JournalAt(std::size_t index) const;

        /// Point d'entree du processus init.
        [[noreturn]] void Run(kernel::proc::Process& process);

        /// Test : ajoute une unite avec une action de demarrage personnalisee.
        bool AddTestUnit(core::StringView name, core::StringView require_list,
                         core::StringView wants, core::StringView after,
                         TestStart start, void* context);
        void ClearForTest();

        /// Analyse une unite depuis un texte (`script` vrai pour .service).
        bool AddUnitTextForTest(core::StringView content, bool script,
                                core::Text& error);

    private:
        bool LoadBuiltins(core::Text& error);
        bool LoadFiles(core::Text& error);
        bool ParseJsonUnit(core::StringView path, core::StringView content,
                           core::Text& error);
        bool ParseScriptUnit(core::StringView path, core::StringView content,
                             core::Text& error);
        bool AddUnit(const Unit& unit, core::Text& error);
        bool StartInternal(Unit& unit, core::Text& error, std::size_t depth);
        bool StartDependencies(const Unit& unit, core::Text& error, std::size_t depth);
        bool Launch(Unit& unit, core::Text& error);
        void StopInternal(Unit& unit, bool restart);
        void MarkFailed(Unit& unit, core::StringView reason);
        void Log(core::StringView unit, core::StringView message);

        bool WriteDefaultFiles(core::Text& error);
        bool EnsureConfigDirectory(core::Text& error);

        Unit m_units[MAX_UNITS]{};
        std::size_t m_count = 0;
        char m_default_target[48] = "default.target";

        JournalEntry m_journal[MAX_JOURNAL]{};
        std::size_t m_journal_head = 0;
        std::size_t m_journal_count = 0;

        bool m_initialised = false;
    };

    [[nodiscard]] Manager& Instance();

    /// Demarre le processus init ; a appeler apres UserlandMain.
    [[nodiscard]] bool Boot(core::Text& error);

    /// PID du processus init, pour les clients.
    [[nodiscard]] kernel::proc::Pid InitPid();

} /* namespace aura::systemd */
