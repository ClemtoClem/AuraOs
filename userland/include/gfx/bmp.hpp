#pragma once

/**
 * @file bmp.hpp
 * @brief Decodage BMP non compresse, sans allocation.
 *
 * Sous-ensemble volontaire : BMP 24 ou 32 bits, compression BI_RGB, lignes
 * ascendantes ou descendantes. Les pixels sont ecrits en XRGB8888 dans un
 * tampon fourni par l'appelant.
 */

#include <cstddef>
#include <cstdint>

namespace aura::gfx::Bmp {

    struct Result {
        bool ok = false;
        std::int32_t width = 0;
        std::int32_t height = 0;
        const char* error = "";
    };

    /// Decode `data` dans `pixels`. `max_width`/`max_height` bornent le tampon.
    [[nodiscard]] Result Decode(const std::uint8_t* data, std::size_t size,
                                std::uint32_t* pixels, std::int32_t max_width,
                                std::int32_t max_height);

} /* namespace aura::gfx::Bmp */
