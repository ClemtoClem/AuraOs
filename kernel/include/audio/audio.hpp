#pragma once

/**
 * @brief Sortie audio PCM du noyau.
 *
 * Le pilote expose un unique flux stéréo 16 bits à 48 kHz. C'est le format
 * natif d'AC'97 et le plus simple à alimenter depuis un décodeur : les formats
 * sources sont convertis et rééchantillonnés côté userland, où le décodeur
 * connaît déjà leurs paramètres.
 *
 * `Play` est volontairement bloquant : il copie un bloc dans un tampon DMA,
 * lance le contrôleur, attend la fin du bloc, puis rend la main. Un lecteur
 * peut ainsi avancer par morceaux sans gérer une file DMA dans le noyau. La
 * latence d'un bloc de quelques milliers de trames reste faible.
 *
 * Une machine sans AC'97 rend `IsReady() == false` ; le userland peut alors
 * afficher une erreur explicite au lieu de bloquer.
 */

#include <cstdint>

namespace aura::kernel::audio {

    struct Info {
        std::uint32_t sample_rate = 0;
        std::uint32_t channels    = 0;
        std::uint32_t bits        = 0;
        bool          ready       = false;
        char          name[32]{};
    };

    /// Met le contrôleur AC'97 en service, si la machine en expose un.
    [[nodiscard]] bool Initialise();

    [[nodiscard]] const Info& DeviceInfo();
    [[nodiscard]] bool        IsReady();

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

} // namespace aura::kernel::audio
