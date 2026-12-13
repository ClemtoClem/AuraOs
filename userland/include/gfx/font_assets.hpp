#pragma once

/**
 * @file font_assets.hpp
 * @brief Polices embarquées dans l'image du système.
 *
 * Tout fichier `.ttf`, `.otf`, `.ttc`, `.psf` ou `.psf.gz` déposé dans
 * `userland/assets/fonts/` est inclus tel quel par l'assembleur (`.incbin`)
 * lors de la construction : le Makefile génère la table ci-dessous. Aucune
 * conversion n'est faite sur l'hôte, et le fichier est lu en place, sans
 * copie, quand il devient police du système.
 */

#include <cstddef>
#include <cstdint>

namespace aura::gfx {

    /// Les bornes sont deux adresses et non une taille : `fin - début` entre
    /// deux symboles n'est pas une expression constante, et la table
    /// demanderait un constructeur statique, que le noyau n'exécute pas.
    struct FontAsset {
        const char* name;  ///< nom du fichier, sans répertoire
        const std::uint8_t* data;
        const std::uint8_t* end;

        [[nodiscard]] std::size_t Size() const { return static_cast<std::size_t>(end - data); }
    };

    /// Table générée ; terminée par une entrée nulle.
    extern const FontAsset FONT_ASSETS[];
    extern const std::size_t FONT_ASSET_COUNT;

} /* namespace aura::gfx */
