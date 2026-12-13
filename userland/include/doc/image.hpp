#pragma once

/**
 * @file image.hpp
 * @brief Decodage des images inserees dans un document : PNG, BMP, PPM.
 *
 * Le resultat est un tampon RGBA (4 octets par pixel, alloue par `malloc`,
 * libere par l'appelant ou confie a `Document::AddPicture`).
 *
 * - PNG : profondeurs 1 a 16 bits, niveaux de gris, RVB, palette (avec
 *   transparence tRNS), gris + alpha, RVBA ; non entrelace.
 * - BMP : 24 ou 32 bits non compresse (`gfx::Bmp`).
 * - PPM/PGM binaires (P6, P5), 8 bits.
 *
 * Les dimensions sont bornees par `MAX_PICTURE_SIDE` et `MAX_PICTURE_PIXELS`.
 */

#include <cstddef>
#include <cstdint>

#include "doc/document.hpp"
#include "lib/text.hpp"

namespace aura::doc {

    [[nodiscard]] bool IsPng(const std::uint8_t* data, std::size_t size);

    /// Decode une image ; `rgba` recoit un tampon `malloc` de largeur x hauteur x 4.
    bool DecodeImage(const std::uint8_t* data, std::size_t size, std::uint32_t& width, std::uint32_t& height,
                     std::uint8_t*& rgba, aura::kernel::lib::SmallText& error);

} /* namespace aura::doc */
