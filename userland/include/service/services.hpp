#pragma once

/**
 * @file services.hpp
 * @brief Demarrage d'un service de fond du userland.
 *
 * L'init supervisor ne connait pas les fonctions internes des services : il
 * demande au module service de lancer un backend designe et recoit son PID.
 * C'est la meme separation que `ExecStart=` dans une unite supervisor.
 */

#include "proc/message.hpp"
#include "service/protocol.hpp"

namespace aura::service {

    /// Lance un backend et rend son PID. Idempotent par service.
    [[nodiscard]] bool LaunchBackend(Service service, aura::kernel::proc::Pid& pid);

    /// Demande l'arret cooperatif de tous les backends connus.
    void StopAllBackends();

} /* namespace aura::service */
