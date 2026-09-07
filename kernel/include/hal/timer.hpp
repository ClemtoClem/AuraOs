#pragma once

/**
 * @brief Abstraction de la source de temps périodique.
 *
 * ## Deux rôles, deux surfaces
 *
 * La minuterie sert à deux choses qui n'ont pas les mêmes besoins :
 *
 * 1. **L'horloge murale** — `Ticks`, `UptimeMs`, `SleepMs` et le gestionnaire
 *    posé par `SetHandler`. Un seul compteur pour toute la machine ; c'est le
 *    cœur d'amorçage qui l'entretient, et lui seul.
 * 2. **La préemption** — le gestionnaire posé par `SetLocalHandler` est appelé
 *    sur *chaque* cœur, à chaque battement de *sa* minuterie. C'est lui qui
 *    alimente l'ordonnanceur local : sans une minuterie par cœur, un fil placé
 *    sur un cœur secondaire y tournerait sans jamais être préempté.
 *
 * ## Le matériel, par architecture
 *
 * | Architecture | Source                    | Portée                          |
 * | ---          | ---                       | ---                             |
 * | x86_64       | PIT 8254 (cœur d'amorçage) + timer du Local APIC (cœurs secondaires) | le PIT est un périphérique unique câblé sur l'IRQ 0 ; le timer de l'APIC est **bancarisé** par cœur |
 * | AArch64      | Generic Timer `CNTV_*_EL0`, PPI 27 du GIC | registres bancarisés : chaque cœur arme le sien |
 * | RISC-V 64    | comparateur `mtimecmp` via l'appel SBI `TIME` | un comparateur par hart |
 *
 * Sur AArch64 et RISC-V, un seul type de minuterie, déjà par cœur. Sur x86_64,
 * le cœur d'amorçage garde le PIT hérité pour l'horloge murale, et les cœurs
 * secondaires — que le PIT n'atteint pas — reçoivent le timer du Local APIC,
 * calibré une fois sur le PIT puis armé à l'identique sur chacun.
 */

#include "types.hpp"

namespace HAL::Timer {

    /// Rappel de l'horloge murale, appelé depuis le contexte d'interruption sur
    /// le seul cœur d'amorçage. L'argument est le nombre total de battements.
    using TickHandler = void (*)(std::uint64_t ticks);

    /**
     * @brief Rappel de préemption, appelé sur **chaque** cœur à chaque battement
     *        de sa propre minuterie, depuis le contexte d'interruption.
     *
     * Il ne reçoit rien : ce qu'il a à savoir — quel cœur, quel fil courant — il
     * le lit du registre par cœur. C'est le point d'entrée de l'ordonnanceur
     * dans le tick.
     */
    using LocalTickHandler = void (*)();

    /**
     * @brief Programmer la minuterie du cœur d'amorçage à la fréquence demandée.
     *
     * Établit la base de temps commune (fréquence effective, remise à zéro du
     * compteur) puis arme la minuterie de ce cœur. Sur x86_64, prépare aussi le
     * vecteur du timer de l'APIC que les cœurs secondaires réclameront ensuite.
     *
     * @param frequency_hz Fréquence des battements en Hertz (1 à 1000 typiquement).
     * @returns `false` si la fréquence est hors des capacités du matériel.
     */
    bool Init(std::uint32_t frequency_hz);

    /**
     * @brief Armer la minuterie du cœur **courant**, sur la base établie par `Init`.
     *
     * À appeler par chaque cœur secondaire à son arrivée, jamais par le cœur
     * d'amorçage : celui-ci est déjà servi par `Init`. Sur AArch64 et RISC-V,
     * arme le comparateur bancarisé ; sur x86_64, calibre le timer du Local APIC
     * au premier appel puis l'arme à l'identique sur les suivants.
     *
     * @returns `false` si `Init` n'a pas encore établi la base de temps, ou si le
     *          cœur n'a pas de minuterie propre exploitable.
     */
    bool InitLocal(void);

    /**
     * @brief Enregistrer le rappel de l'horloge murale. Passer nullptr le détache.
     *        Seul le cœur d'amorçage l'invoque.
     */
    void SetHandler(TickHandler handler);

    /**
     * @brief Enregistrer le rappel de préemption, commun à tous les cœurs.
     *        Passer nullptr le détache.
     *
     * Posé une fois par le cœur d'amorçage avant le démarrage des cœurs
     * secondaires : ceux-ci le liront tel quel, sans qu'aucune synchronisation
     * explicite ne soit nécessaire — le réveil d'un cœur comporte la barrière.
     */
    void SetLocalHandler(LocalTickHandler handler);

    /// @returns Le nombre de battements écoulés depuis `Init` (cœur d'amorçage).
    std::uint64_t Ticks(void);

    /// @returns La fréquence effective de la minuterie, en Hertz.
    std::uint32_t Frequency(void);

    /// @returns Le temps écoulé depuis `Init`, en millisecondes.
    std::uint64_t UptimeMs(void);

    // ========================================================================
    // Horloge monotone de haute résolution
    // ========================================================================
    //
    // Le compteur de battements répond à « combien de ticks » ; il ne sait pas
    // dater un événement plus finement qu'à la milliseconde. Mesurer la durée
    // d'une commutation, horodater une trace, calculer un délai d'attente : rien
    // de tout cela ne tient dans une résolution d'un millième de seconde.
    //
    // Les trois architectures possèdent pourtant un compteur libre bien plus
    // fin. On l'expose tel quel — sa valeur brute et sa cadence — plutôt que de
    // convertir dans chaque backend : la conversion est la même partout, et
    // n'a aucune raison d'être écrite trois fois.
    //
    // | Architecture | Compteur | Résolution typique sur QEMU |
    // | --- | --- | --- |
    // | x86_64 | HPET, à défaut le compteur de battements | 10 ns |
    // | AArch64 | `CNTVCT_EL0` | 16 ns (62,5 MHz) |
    // | RISC-V 64 | CSR `time` | 100 ns (10 MHz) |

    /**
     * @brief Valeur brute du compteur libre de la machine.
     *
     * Monotone : il n'est jamais remis à zéro et ne reboucle pas avant des
     * siècles. Son origine n'a aucun sens en soi — seules les différences en ont.
     */
    std::uint64_t Counter(void);

    /// Cadence de `Counter`, en Hertz. Zéro si aucun compteur n'est exploitable.
    std::uint64_t CounterFrequency(void);

    /**
     * @brief Temps écoulé depuis une origine arbitraire, en nanosecondes.
     *
     * @returns 0 si la machine n'offre aucun compteur exploitable.
     *
     * @note La division est faite en deux temps — quotient puis reste — et ce
     *       n'est pas un raffinement : `Counter() * 1'000'000'000` déborde
     *       soixante-quatre bits en quelques minutes à peine sur un compteur de
     *       quelques dizaines de mégahertz.
     */
    [[nodiscard]] inline std::uint64_t Nanoseconds(void) {
        const std::uint64_t frequency = CounterFrequency();
        if (frequency == 0) {
            return 0;
        }

        const std::uint64_t ticks = Counter();
        constexpr std::uint64_t NANOSECONDS_PER_SECOND = 1'000'000'000ull;

        return (ticks / frequency) * NANOSECONDS_PER_SECOND +
               ((ticks % frequency) * NANOSECONDS_PER_SECOND) / frequency;
    }

    /**
     * @brief Attente active d'au moins `milliseconds` millisecondes.
     *
     * Nécessite que les interruptions soient actives ; sans ordonnanceur, c'est
     * une boucle d'attente qui rend la main au CPU via `HAL::CPU::Halt`.
     */
    void SleepMs(std::uint64_t milliseconds);

} /* namespace HAL::Timer */
