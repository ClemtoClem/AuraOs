#pragma once

/**
 * @brief Contrat de changement de mode graphique.
 *
 * Le framebuffer décrit par le firmware a une résolution fixe. Certaines
 * machines — la carte VGA standard de QEMU sur x86_64 — savent en programmer
 * une autre. Cette façade cache les registres Bochs VBE au reste du noyau ;
 * les architectures qui n'ont pas de mode programmable rendent simplement
 * `false`.
 *
 * Le changement ne remplace pas le framebuffer : il ne fait que reprogrammer
 * le contrôleur. C'est à l'appelant de vérifier que la nouvelle surface tient
 * dans la projection existante, ou de la reprojeter.
 */

#include <cstdint>

namespace HAL::Display {

    /// Le contrôleur sait-il changer de résolution ?
    [[nodiscard]] bool IsSupported();

    /// Nom du backend, pour le journal de démarrage.
    [[nodiscard]] const char* Name();

    /**
     * @brief Programme un mode graphique linéaire.
     *
     * @param width,height Dimensions demandées.
     * @param bpp Profondeur, 32 pour XRGB8888.
     * @returns `false` si le mode n'est pas programmable ou si le contrôleur
     *          ne le reconnaît pas.
     */
    [[nodiscard]] bool SetMode(std::uint32_t width, std::uint32_t height,
                               std::uint32_t bpp = 32);

} // namespace HAL::Display
