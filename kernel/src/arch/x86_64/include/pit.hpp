#pragma once

/**
 * @brief Pilote du Programmable Interval Timer 8253/8254.
 */

#include <cstdint>

namespace x86_64::PIT {

    /// Fréquence de l'oscillateur du PIT, en Hertz (~1,193182 MHz).
    constexpr std::uint32_t BASE_FREQUENCY = 1193182;

    /// Bornes de fréquence programmable, imposées par un diviseur sur 16 bits.
    constexpr std::uint32_t MIN_FREQUENCY = 19;      // BASE_FREQUENCY / 65535
    constexpr std::uint32_t MAX_FREQUENCY = BASE_FREQUENCY;

    /**
     * @brief Programmer le canal 0 en mode 3 (onde carrée) à la fréquence demandée.
     * @returns La fréquence réellement obtenue, ou 0 si la demande est hors bornes.
     */
    std::uint32_t Init(std::uint32_t frequency_hz);

} // namespace x86_64::PIT
