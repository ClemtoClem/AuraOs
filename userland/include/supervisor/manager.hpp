#pragma once

/**
 * @file manager.hpp
 * @brief Init et gestionnaire d'unites.
 *
 * Le gestionnaire est execute dans le processus `init`, seul a modifier la
 * table des unites. Les clients (shell, gestionnaire de taches) lui envoient
 * des commandes par boite aux lettres, ce qui evite tout verrou partage entre
 * services. Les tests peuvent appeler directement les methodes avant le boot.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"
#include "proc/message.hpp"
#include "proc/process.hpp"
#include "supervisor/unit.hpp"

namespace aura::supervisor {

    class Manager {
    public:
        static constexpr std::size_t MAX_UNITS = 32;
        static constexpr std::size_t MAX_JOURNAL = 64;

        Manager() = default;
        Manager(const Manager&) = delete;
        Manager& operator=(const Manager&) = delete;

        /// Charge /etc/aura/supervisor, en creant les fichiers par defaut si besoin.
        bool Initialise(aura::kernel::lib::Text& error);

        /// Recharge les fichiers de configuration sans toucher aux processus actifs.
        bool Reload(aura::kernel::lib::Text& error);

        bool Start(aura::kernel::lib::StringView name, aura::kernel::lib::Text& error);
        bool Stop(aura::kernel::lib::StringView name, aura::kernel::lib::Text& error);
        bool Restart(aura::kernel::lib::StringView name, aura::kernel::lib::Text& error);
        bool StartTarget(aura::kernel::lib::StringView name, aura::kernel::lib::Text& error);

        /// Surveille les processus, applique les redemarrages et l'ordre.
        void Poll();

        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] const Unit* At(std::size_t index) const;
        [[nodiscard]] Unit* Find(aura::kernel::lib::StringView name);
        [[nodiscard]] const Unit* Find(aura::kernel::lib::StringView name) const;
        [[nodiscard]] const char* DefaultTarget() const { return m_default_target; }

        [[nodiscard]] std::size_t JournalCount() const { return m_journal_count; }
        [[nodiscard]] const JournalEntry* JournalAt(std::size_t index) const;

        /// Point d'entree du processus init.
        void Run(aura::kernel::proc::Process& process);

        /// Test : ajoute une unite avec une action de demarrage personnalisee.
        bool AddTestUnit(aura::kernel::lib::StringView name, aura::kernel::lib::StringView require_list,
                         aura::kernel::lib::StringView wants, aura::kernel::lib::StringView after,
                         TestStart start, void* context);
        void ClearForTest();

        /// Analyse une unite depuis un texte (`script` vrai pour .service).
        bool AddUnitTextForTest(aura::kernel::lib::StringView content, bool script,
                                aura::kernel::lib::Text& error);

    private:
        bool LoadBuiltins(aura::kernel::lib::Text& error);
        bool LoadFiles(aura::kernel::lib::Text& error);
        bool ParseJsonUnit(aura::kernel::lib::StringView path, aura::kernel::lib::StringView content,
                           aura::kernel::lib::Text& error);
        bool ParseScriptUnit(aura::kernel::lib::StringView path, aura::kernel::lib::StringView content,
                             aura::kernel::lib::Text& error);
        bool AddUnit(const Unit& unit, aura::kernel::lib::Text& error);
        bool StartInternal(Unit& unit, aura::kernel::lib::Text& error, std::size_t depth);
        bool StartDependencies(const Unit& unit, aura::kernel::lib::Text& error, std::size_t depth);
        bool Launch(Unit& unit, aura::kernel::lib::Text& error);
        void StopInternal(Unit& unit, bool restart);
        void MarkFailed(Unit& unit, aura::kernel::lib::StringView reason);
        void Log(aura::kernel::lib::StringView unit, aura::kernel::lib::StringView message);

        bool WriteDefaultFiles(aura::kernel::lib::Text& error);
        bool EnsureConfigDirectory(aura::kernel::lib::Text& error);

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
    [[nodiscard]] bool Boot(aura::kernel::lib::Text& error);

    /// PID du processus init, pour les clients.
    [[nodiscard]] aura::kernel::proc::Pid InitPid();

} /* namespace aura::supervisor */
