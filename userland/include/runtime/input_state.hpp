#pragma once

/**
 * @file input_state.hpp
 * @brief Dernier etat d'entree partage entre les services userland.
 *
 * Le service d'entree est le seul a lire la file du noyau. Il publie ici une
 * photographie des boutons et de la position, que le shell peut consulter sans
 * consommer les evenements destines au compositeur. Ce n'est pas un canal de
 * commande : c'est un cache en lecture seule, protege par un verrou leger.
 */

#include <cstdint>

namespace aura::runtime {

    struct InputState {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::uint8_t buttons = 0;
        std::uint32_t last_key = 0;
        bool valid = false;
    };

    [[nodiscard]] InputState& SharedInput();

} /* namespace aura::runtime */
