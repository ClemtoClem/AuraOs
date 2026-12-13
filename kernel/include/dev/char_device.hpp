#pragma once

/**
 * @file char_device.hpp
 * @brief Un flux d'octets : console, port série, `/dev/null`.
 *
 * Pas de position : un flux se lit dans l'ordre où il arrive, et le curseur
 * qu'un fichier ouvert porte n'a pas de sens pour lui. Le devfs l'ignore donc,
 * et c'est tout ce qu'il y a à adapter — un flux se lit comme un fichier.
 */

#include <cstddef>

#include "dev/error.hpp"
#include "lib/span.hpp"

namespace aura::kernel::dev {

    class CharDevice {
    public:
        CharDevice()                             = default;
        CharDevice(const CharDevice&)            = delete;
        CharDevice& operator=(const CharDevice&) = delete;

        virtual ~CharDevice() = default;

        /**
         * @brief Lit ce qui est disponible, au plus la taille de la vue.
         * @returns Le nombre d'octets lus ; zéro signifie « fin du flux ».
         */
        [[nodiscard]] virtual DeviceResult<std::size_t> Read(lib::Span<std::uint8_t> destination) = 0;

        /// @returns Le nombre d'octets acceptés, qui peut être inférieur à la vue.
        [[nodiscard]] virtual DeviceResult<std::size_t> Write(lib::Span<const std::uint8_t> source) = 0;
    };

} // namespace aura::kernel::dev
