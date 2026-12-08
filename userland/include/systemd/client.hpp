#pragma once

/**
 * @file client.hpp
 * @brief Client de commandes adresse au processus init.
 */

#include "core/text.hpp"

namespace aura::systemd {

    enum class Action : std::uint8_t {
        Start,
        Stop,
        Restart,
        Status,
        List,
        Journal,
        Reload,
    };

    const char* ActionName(Action action);
    [[nodiscard]] bool ParseAction(core::StringView text, Action& action);

    /// Envoie une commande a init et attend sa reponse.
    [[nodiscard]] bool Call(Action action, core::StringView unit,
                            core::Text& response, std::uint64_t timeout_ms = 1000);

} /* namespace aura::systemd */
