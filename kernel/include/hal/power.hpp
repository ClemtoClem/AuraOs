#pragma once

/**
 * @file power.hpp
 * @brief Arret et redemarrage de la machine.
 *
 * Chaque architecture expose un mecanisme different, mais tous rendent la main
 * en cas d'echec : une machine virtuelle ou un firmware qui ne repond pas ne
 * doit pas transformer un `poweroff` en blocage silencieux. En cas de succes,
 * la fonction ne revient jamais.
 */

namespace HAL::Power {

    /// Eteint la machine. @returns `false` si le firmware n'offre pas le chemin.
    [[nodiscard]] bool Shutdown();

    /// Redemarre la machine. @returns `false` si aucun mecanisme n'est disponible.
    [[nodiscard]] bool Restart();

    /// Nom court du mecanisme employe, pour le journal de demarrage.
    [[nodiscard]] const char* BackendName();

} /* namespace HAL::Power */
