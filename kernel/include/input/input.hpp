#pragma once

/**
 * @file input.hpp
 * @brief Point d'entree commun des pilotes d'entree.
 *
 * Les caracteristiques materielles restent dans `arch/<arch>/input.cpp` : un
 * controleur PS/2 n'existe pas sur la machine `virt` d'AArch64, et le noyau ne
 * doit pas pretendre le contraire. Ce que le userland voit, lui, est identique
 * partout : une file d'evenements et un nom de pilote.
 */

#include "hal/timer.hpp"
#include "input/event.hpp"
#include "input/queue.hpp"

namespace kernel::input {

    /**
     * @brief Met en service le clavier et la souris, si la machine en a.
     *
     * Idempotent. Un echec n'est pas fatal : le systeme demarre sans entree
     * physique, ce qui est exactement ce que fait `make test`.
     */
    [[nodiscard]] bool Initialise();

    /// Nom du pilote retenu, ou "aucun".
    [[nodiscard]] const char* DriverName();

    /// Publie un evenement date depuis un pilote, typiquement une IRQ.
    bool Publish(const Event& event);

} /* namespace kernel::input */
