#pragma once

/**
 * @brief Supervisor Binary Interface — appels au firmware en mode machine.
 *
 * Le noyau s'exécute en mode superviseur et n'a donc accès ni au CLINT, ni à
 * l'arrêt de la machine, ni au réveil des autres harts. Ces services sont rendus
 * par le firmware en mode machine (OpenSBI) via l'instruction `ecall`, selon une
 * convention normalisée : a7 = identifiant d'extension, a6 = fonction,
 * a0..a5 = arguments, a0 = code d'erreur et a1 = valeur en retour.
 */

#include <cstdint>

namespace riscv64::SBI {

    /// Valeur de retour d'un appel SBI.
    struct Result {
        long error;
        long value;

        constexpr bool Ok() const { return error == 0; }
    };

    /// Codes d'erreur normalisés.
    constexpr long SUCCESS         =  0;
    constexpr long ERR_FAILED      = -1;
    constexpr long ERR_NOT_SUPPORTED = -2;

    /// Extensions utilisées.
    constexpr std::uint64_t EXTENSION_BASE  = 0x10;
    constexpr std::uint64_t EXTENSION_TIME  = 0x54494D45; // "TIME"
    constexpr std::uint64_t EXTENSION_SRST  = 0x53525354; // "SRST", arrêt/redémarrage
    /// Extension héritée : un identifiant d'extension par fonction.
    constexpr std::uint64_t LEGACY_SET_TIMER    = 0x00;
    constexpr std::uint64_t LEGACY_CONSOLE_PUTCHAR = 0x01;

    /**
     * @brief Émettre un appel SBI.
     */
    Result Call(std::uint64_t extension, std::uint64_t function,
                std::uint64_t arg0 = 0, std::uint64_t arg1 = 0, std::uint64_t arg2 = 0);

    /**
     * @brief Programmer la prochaine interruption de minuterie.
     * @param absolute_time Valeur absolue du compteur `time` à atteindre.
     */
    bool SetTimer(std::uint64_t absolute_time);

    /**
     * @brief Version de la spécification implémentée par le firmware, ou 0.
     */
    std::uint64_t SpecificationVersion(void);

    /**
     * @brief Identifiant du firmware (0 = Berkeley BBL, 1 = OpenSBI, ...).
     */
    std::uint64_t ImplementationId(void);

    /// Nom lisible du firmware, déduit de ImplementationId.
    const char* ImplementationName(void);

    /**
     * @brief Vérifier qu'une extension est disponible.
     */
    bool ProbeExtension(std::uint64_t extension);

    /**
     * @brief Éteindre la machine (extension SRST, sinon appel hérité).
     */
    [[noreturn]] void Shutdown(void);

} // namespace riscv64::SBI
