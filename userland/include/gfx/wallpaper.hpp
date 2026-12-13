#pragma once

/**
 * @file wallpaper.hpp
 * @brief Fonds d'ecran du bureau : styles proceduraux ou image BMP.
 *
 * Un fond est calcule une seule fois, a la taille logique de l'ecran, dans un
 * tampon que le compositeur recopie ensuite par lignes. Le recalcul n'a lieu
 * qu'au changement de parametre ou de resolution.
 *
 * Les styles sont des degrades et des halos calcules en entiers. Une trame
 * ordonnee de Bayer est ajoutee : sur un framebuffer 16 bits (RGB565), elle
 * remplace les bandes visibles d'un degrade par un grain imperceptible.
 *
 * `spec` est soit l'identifiant d'un style (`aurora`, `bloom`...), soit le
 * chemin absolu d'un BMP 24/32 bits, lu ligne par ligne et recadre pour
 * couvrir l'ecran sans deformation.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"
#include "gfx/canvas.hpp"
#include "gfx/color.hpp"

namespace aura::gfx::wallpaper {

    struct Style {
        const char* id;
        const char* name;
        Color top;     ///< Apercu : couleur haute.
        Color bottom;  ///< Apercu : couleur basse.
    };

    [[nodiscard]] std::size_t Count();
    [[nodiscard]] const Style& At(std::size_t index);
    /// Indice du style `id`, ou `Count()` s'il est inconnu.
    [[nodiscard]] std::size_t IndexOf(aura::kernel::lib::StringView id);

    /// Remplit tout le canevas. Un style inconnu ou un BMP illisible retombe
    /// sur le premier style. @returns `false` dans ce cas de repli.
    bool Render(aura::kernel::lib::StringView spec, Canvas& target);

} /* namespace aura::gfx::wallpaper */
