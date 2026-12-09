#pragma once

/**
 * @file splash.hpp
 * @brief Ecran de demarrage dessine par le noyau.
 *
 * Le userland n'est pret qu'apres la memoire, les fichiers, les peripheriques
 * et l'ordonnanceur. Sans splash, l'ecran reste noir pendant ce temps. Le noyau
 * dessine donc un ecran minimal, adapte a la resolution physique (800x600 ou
 * HDMI 4K), puis le compositeur le remplace par le bureau.
 *
 * Le splash n'alloue rien et ne depend pas du userland. Il ecrit directement
 * dans la projection framebuffer, uniquement pendant l'amorcage.
 */

#include <cstdint>

namespace kernel::gfx::Splash {

    /// Echelles choisies pour une resolution physique.
    struct Metrics {
        std::uint32_t unit = 1;
        std::uint32_t title_scale = 2;
        std::uint32_t subtitle_scale = 1;
    };

    /// Calcul pur, testable sans framebuffer (800x600, 1080p, 4K).
    [[nodiscard]] Metrics MetricsFor(std::uint32_t width, std::uint32_t height);

    /// Dessine l'ecran initial et retourne `true` si l'affichage est pret.
    [[nodiscard]] bool Show();

    /// Met a jour la barre et le libelle d'etape (0..100).
    void Advance(std::uint32_t percent, const char* label);

    /// Redessine le fond et l'etat courant. Utile apres un test graphique qui a
    /// couvert l'ecran avec sa propre image.
    void Refresh();

    /// Termine la barre avant le passage au compositeur.
    void Finish();

    /// Le splash a-t-il ete dessine sur cette machine ?
    [[nodiscard]] bool IsVisible();

} /* namespace kernel::gfx::Splash */
