#pragma once

/**
 * @file unit.hpp
 * @brief Unite de service.
 *
 * `service` correspond a `Type=service`, `target` a un objectif de demarrage.
 * Les dependances sont exprimees par des listes de noms separees par des
 * virgules, exactement comme dans les fichiers unit supervisor. Les unites sont
 * chargees depuis `/etc/aura/supervisor/xxxx.json` (ou `.service` en syntaxe script
 * declarative), avec un jeu de secours compile dans l'image.
 */

#include <cstdint>

#include "lib/text.hpp"

namespace aura::supervisor {

    enum class UnitType : std::uint8_t { Service, Application, Target };
    enum class UnitState : std::uint8_t {
        Inactive,
        Activating,
        Active,
        Deactivating,
        Failed,
    };
    enum class RestartPolicy : std::uint8_t { Never, OnFailure, Always };

    const char* Describe(UnitType type);
    const char* Describe(UnitState state);
    const char* Describe(RestartPolicy policy);
    [[nodiscard]] RestartPolicy ParseRestart(aura::kernel::lib::StringView value);

    struct Unit;

    /// Action de demarrage injectee par les tests.
    using TestStart = bool (*)(Unit& unit, void* context);

    struct Unit {
        char name[48]{};
        char description[96]{};
        char exec[32]{};
        char require_list[160]{};
        char wants[160]{};
        char after[160]{};
        UnitType type = UnitType::Service;
        RestartPolicy restart = RestartPolicy::Never;
        bool enabled = true;
        UnitState state = UnitState::Inactive;
        std::int32_t pid = 0;
        std::uint32_t restarts = 0;
        std::uint64_t restart_at = 0;
        bool restart_pending = false;
        bool stop_requested = false;
        TestStart test_start = nullptr;
        void* test_context = nullptr;
    };

    /// Ce que le shell et le gestionnaire de taches affichent.
    struct Status {
        char name[48]{};
        char description[96]{};
        UnitType type = UnitType::Service;
        UnitState state = UnitState::Inactive;
        std::int32_t pid = 0;
        std::uint32_t restarts = 0;
    };

    struct JournalEntry {
        std::uint64_t timestamp_ms = 0;
        char unit[48]{};
        char message[96]{};
    };

} /* namespace aura::supervisor */
