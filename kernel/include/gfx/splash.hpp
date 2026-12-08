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

    /// Dessine l'ecran initial et retourne `true` si l'affichage est pret.
    [[nodiscard]] bool Show();

    /// Met a jour la barre et le libelle d'etape (0..100).
    void Advance(std::uint32_t percent, const char* label);

    /// Termine la barre avant le passage au compositeur.
    void Finish();

    /// Le splash a-t-il ete dessine sur cette machine ?
    [[nodiscard]] bool IsVisible();

} /* namespace kernel::gfx::Splash */
