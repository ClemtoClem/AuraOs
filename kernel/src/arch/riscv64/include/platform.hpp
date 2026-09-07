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

    /**
     * @brief L'extension Zbc — multiplication sans retenue — est-elle présente ?
     *
     * RISC-V n'expose aucun registre d'identification des extensions au mode
     * superviseur : contrairement au `CPUID` du x86 ou à `ID_AA64ISAR0_EL1` de
     * l'ARM, il n'y a rien à interroger. La seule source est la chaîne
     * `riscv,isa` que le Device Tree attache à chaque cœur.
     *
     * `false` tant que le Device Tree n'a pas été lu, ce qui est le repli sûr :
     * le calcul reste exact, seulement plus lent.
     */
    [[nodiscard]] bool HasZbc(void);

    /**
     * @brief Analyser une chaîne `riscv,isa` et en retenir les extensions.
     *
     * @param isa Chaîne terminée par un zéro, du genre
     *            `"rv64imafdc_zicsr_zifencei_zba_zbb_zbc"`.
     */
    void SetIsaString(const char* isa);

} // namespace riscv64
