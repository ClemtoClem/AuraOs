#pragma once

/**
 * @brief Abstraction de la source de temps periodique.
 *
 * x86_64 : PIT 8253/8254 (canal 0, mode 3) cable sur l'IRQ 0.
 * AArch64 : Generic Timer (CNTV_*_EL0) cable sur le PPI 27 du GIC.
 */

#include "types.hpp"

namespace HAL::Timer {

    /// Callback appele à chaque tick, depuis le contexte d'interruption.
    using TickHandler = void (*)(std::uint64_t ticks);

    /**
     * @brief Programmer le timer à la frequence demandee.
     * @param frequency_hz Frequence des ticks en Hertz (1 a 1000 typiquement).
     * @returns `false` si la frequence est hors des capacites du materiel.
     */
    bool Init(std::uint32_t frequency_hz);

    /**
     * @brief Enregistrer le callback de tick (necessaire au multitache preemptif).
     *        Passer nullptr pour le detacher.
     */
    void SetHandler(TickHandler handler);

    /// @returns Le nombre de ticks ecoules depuis HAL::Timer::Init.
    std::uint64_t Ticks(void);

    /// @returns La frequence effective du timer, en Hertz.
    std::uint32_t Frequency(void);

    /// @returns Le temps ecoule depuis HAL::Timer::Init, en millisecondes.
    std::uint64_t UptimeMs(void);

    /**
     * @brief Attente active d'au moins `milliseconds` millisecondes.
     *
     * Necessite que les interruptions soient actives ; sans ordonnanceur, c'est
     * une boucle d'attente qui rend la main au CPU via HAL::CPU::Halt.
     */
    void SleepMs(std::uint64_t milliseconds);

} /* namespace HAL::Timer */
