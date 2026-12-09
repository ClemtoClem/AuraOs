#pragma once

/**
 * @file display_layout.hpp
 * @brief Resolution logique et mise a l'echelle du compositeur.
 *
 * ## Le modele de SDL3
 * Un renderer SDL3 distingue la taille logique de la cible de la taille
 * physique de la fenetre. Le jeu ou l'interface dessine dans l'espace logique ;
 * `SDL_LOGICAL_PRESENTATION_LETTERBOX` agrandit cet espace en conservant le
 * rapport d'aspect, puis centre le resultat.
 *
 * AuraOS suit exactement ce modele, sans flottants :
 * - la resolution logique est plafonnee a 1920x1080 et garde le rapport
 *   d'aspect physique ;
 * - le framebuffer presente cette image a la resolution native (800x600,
 *   1080p, 4K) ;
 * - la souris est ramenee des pixels physiques vers l'espace logique.
 *
 * Une interface dessinee en 1920x1080 sur un ecran 3840x2160 est donc agrandie
 * exactement deux fois, ce qui conserve des traits nets et evite un tampon de
 * composition de 33 Mio.
 */

#include <cstdint>

#include "gfx/geometry.hpp"

namespace aura::gfx {

    struct DisplayLayout {
        Size<std::int32_t> logical{};
        Rect<std::int32_t> destination{};

        [[nodiscard]] constexpr std::int32_t ScaleX10() const {
            return logical.width > 0
                       ? (destination.width * 10) / logical.width
                       : 10;
        }

        /// Ramene un point physique dans l'espace logique, en le bornant.
        [[nodiscard]] constexpr Point<std::int32_t> ToLogical(Point<std::int32_t> physical) const {
            if (destination.width <= 0 || destination.height <= 0) {
                return Point{};
            }
            const std::int32_t local_x = physical.x - destination.x;
            const std::int32_t local_y = physical.y - destination.y;
            std::int32_t x = 0;
            std::int32_t y = 0;
            if (destination.width != logical.width) {
                x = (local_x * logical.width) / destination.width;
            } else {
                x = local_x;
            }
            if (destination.height != logical.height) {
                y = (local_y * logical.height) / destination.height;
            } else {
                y = local_y;
            }
            if (x < 0) x = 0;
            if (y < 0) y = 0;
            if (x >= logical.width) x = logical.width - 1;
            if (y >= logical.height) y = logical.height - 1;
            return Point{x, y};
        }

        /// Convertit un rectangle logique vers la zone physique correspondante.
        [[nodiscard]] constexpr Rect<std::int32_t> ToPhysical(Rect<std::int32_t> logical_rect) const {
            if (logical.width <= 0 || logical.height <= 0) {
                return Rect{};
            }
            return Rect{
                destination.x + (logical_rect.x * destination.width) / logical.width,
                destination.y + (logical_rect.y * destination.height) / logical.height,
                (logical_rect.width * destination.width) / logical.width,
                (logical_rect.height * destination.height) / logical.height,
            };
        }
    };

    /// Calcule l'espace logique pour une resolution physique.
    [[nodiscard]] constexpr DisplayLayout LayoutFor(Size<std::int32_t> physical) {
        DisplayLayout layout{};
        if (physical.width <= 0 || physical.height <= 0) {
            layout.logical = Size{800, 600};
            layout.destination = Rect{0, 0, 800, 600};
            return layout;
        }

        std::int32_t width = physical.width;
        std::int32_t height = physical.height;

        // Plafond 1920x1080 en conservant le rapport d'aspect.
        if (width > 1920) {
            height = (height * 1920) / width;
            width = 1920;
        }
        if (height > 1080) {
            width = (width * 1080) / height;
            height = 1080;
        }
        if (width < 320) width = 320;
        if (height < 200) height = 200;

        layout.logical = Size{width, height};

        // Meme calcul que PresentScaled : letterbox centre, entier.
        std::int32_t destination_width = physical.width;
        std::int32_t destination_height = physical.height;
        const std::int64_t source_ratio =
            static_cast<std::int64_t>(width) * physical.height;
        const std::int64_t screen_ratio =
            static_cast<std::int64_t>(height) * physical.width;
        if (source_ratio > screen_ratio) {
            destination_height = (height * physical.width) / width;
        } else {
            destination_width = (width * physical.height) / height;
        }
        if (destination_width < 1) destination_width = 1;
        if (destination_height < 1) destination_height = 1;
        if (destination_width > physical.width) destination_width = physical.width;
        if (destination_height > physical.height) destination_height = physical.height;

        layout.destination = Rect{
            (physical.width - destination_width) / 2,
            (physical.height - destination_height) / 2,
            destination_width,
            destination_height,
        };
        return layout;
    }

} /* namespace aura::gfx */
