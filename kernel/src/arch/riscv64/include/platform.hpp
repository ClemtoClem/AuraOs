#pragma once

/**
 * @brief Paramètres de la plateforme découverts dans le Device Tree.
 *
 * Contrairement au x86, où la fréquence du PIT est une constante universelle,
 * la cadence du compteur `time` de RISC-V dépend de la carte : elle n'est
 * connaissable qu'en lisant /cpus/timebase-frequency.
 */

#include <cstdint>

namespace riscv64 {

    /// Cadence du compteur `time`, en Hertz. 0 si elle n'a pas pu être lue.
    std::uint64_t TimebaseFrequency(void);

    /// Renseignée par HAL::EarlyInit à partir du Device Tree.
    void SetTimebaseFrequency(std::uint64_t hertz);

} // namespace riscv64
