#pragma once

/**
 * @brief Contrat interne des contrôleurs audio.
 *
 * Public uniquement pour les pilotes du noyau. Le userland ne voit que
 * `audio::Play` et les quelques fonctions de la façade.
 */

#include <cstdint>

#include "audio/audio.hpp"

namespace aura::kernel::audio::detail {

    struct BackendOps {
        /// Joue un bloc stéréo 16 bits. Bloquant.
        bool (*play)(void* context, const std::int16_t* pcm, std::uint32_t frames);
        /// Arrête le transfert courant.
        void (*stop)(void* context);
        /// Règle le volume matériel. Peut être nul si le contrôleur ne le sait pas.
        bool (*set_volume)(void* context, std::uint32_t percent);
    };

    struct Backend {
        const char*       name = "";
        const BackendOps* ops  = nullptr;
        void*             context = nullptr;
        Info              info{};
        std::uint32_t     priority = 0;
    };

    /**
     * @brief Déclare un contrôleur prêt à servir.
     *
     * Le contrôleur de plus forte priorité devient actif. Un pilote peut
     * enregistrer son backend après `Initialise()` : c'est le cas de
     * virtio-sound, découvert par le gestionnaire de périphériques puis lié
     * une fois l'allocateur DMA disponible.
     */
    bool Register(const Backend& backend);

    /// Retire le backend dont le contexte correspond, lors d'un détachement.
    bool Unregister(void* context);

    /// Sondes directes, appelées par `Initialise()`.
    bool ProbeAc97();
    bool ProbeHda();

} // namespace aura::kernel::audio::detail
