#pragma once

/**
 * @brief Sortie audio PCM du noyau.
 *
 * La façade expose un flux stéréo 16 bits à 48 kHz, le format commun à tous
 * les contrôleurs pris en charge : AC'97, Intel HDA et virtio-sound. Les
 * formats sources sont convertis et rééchantillonnés côté userland, où le
 * décodeur connaît déjà leurs paramètres.
 *
 * `Play` reste volontairement bloquant : il copie un bloc dans la mémoire du
 * contrôleur, lance le transfert, attend la fin du bloc, puis rend la main.
 * Un mélangeur peut ainsi avancer par périodes sans gérer une file DMA dans
 * le noyau. La latence d'un bloc de quelques milliers de trames reste faible.
 *
 * Une machine sans contrôleur audio rend `IsReady() == false` ; le userland
 * peut alors afficher une erreur explicite au lieu de bloquer.
 */

#include <cstdint>

namespace aura::kernel::audio {

    struct Info {
        std::uint32_t sample_rate = 0;
        std::uint32_t channels    = 0;
        std::uint32_t bits        = 0;
        std::uint32_t capacity_frames = 0;
        std::uint32_t volume      = 100;   ///< Pourcentage, 0 à 100.
        std::uint32_t period_frames = 0;   ///< Période DMA quand elle est connue.
        bool          ready       = false;
        char          name[32]{};
    };

    /// Met le premier contrôleur disponible en service.
    /// Priorité : Intel HDA, virtio-sound, AC'97.
    [[nodiscard]] bool Initialise();

    [[nodiscard]] const Info& DeviceInfo();
    [[nodiscard]] bool        IsReady();
    [[nodiscard]] const char* BackendName();

    /// Nombre maximal de trames stéréo acceptées par `Play`.
    [[nodiscard]] std::uint32_t CapacityFrames();

    /**
     * @brief Joue un bloc PCM stéréo 16 bits.
     *
     * @param pcm    Trames entrelacées gauche/droite.
     * @param frames Nombre de trames, au plus `CapacityFrames()`.
     * @returns `false` si le contrôleur est absent, le bloc trop grand ou le
     *          transfert DMA en échec.
     */
    [[nodiscard]] bool Play(const std::int16_t* pcm, std::uint32_t frames);

    /// Arrête le flux courant.
    void Stop();

    /// Règle le volume matériel. `percent` est borné à 0..100.
    /// @returns `false` si le contrôleur ne sait pas régler son volume.
    [[nodiscard]] bool SetVolume(std::uint32_t percent);

    /// Dernier volume appliqué, en pourcentage.
    [[nodiscard]] std::uint32_t Volume();

} // namespace aura::kernel::audio
