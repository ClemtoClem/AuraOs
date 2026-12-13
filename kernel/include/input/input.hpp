#pragma once

/**
 * @file input.hpp
 * @brief Point d'entree commun des pilotes d'entree.
 *
 * Les caracteristiques materielles restent dans `arch/<arch>/input.cpp` : un
 * controleur PS/2 n'existe pas sur la machine `virt` d'AArch64, et le noyau ne
 * doit pas pretendre le contraire. Ce que le userland voit, lui, est identique
 * partout : une file d'evenements *bruts* (`RawEvent`) et un nom de pilote.
 * L'interpretation (modificateurs, disposition, curseur) est faite en userland.
 */

#include "hal/timer.hpp"
#include "input/raw.hpp"
#include "input/queue.hpp"

namespace aura::kernel::input {

    /**
     * @brief Met en service le clavier et la souris, si la machine en a.
     *
     * Idempotent. Un echec n'est pas fatal : le systeme demarre sans entree
     * physique, ce qui est exactement ce que fait `make test`.
     */
    [[nodiscard]] bool Initialise();

    /// Nom du pilote retenu, ou "aucun".
    [[nodiscard]] const char* DriverName();

    /// Publie un evenement brut date, depuis un pilote (typiquement une IRQ).
    bool Publish(const RawEvent& event);

    /**
     * @brief Pilote d'entree sans interruption (virtio-input) : il est
     *        interroge a chaque lecture de la file par le userland.
     *
     * Les files virtio sont scrutees (voir dev/virtio/virtio.hpp) : plutot
     * qu'un fil dedie qui tournerait a vide, le service d'entree, qui lit la
     * file toutes les quelques millisecondes, declenche lui-meme la collecte.
     */
    using PollFn = void (*)(void* context);
    bool RegisterPoller(PollFn poll, void* context);
    void UnregisterPoller(void* context);
    /// Collecte les evenements en attente chez les pilotes interroges.
    void PollDevices();

    /// Attribue un numero de peripherique d'entree (journal, `RawEvent::device`).
    [[nodiscard]] std::uint8_t NextDeviceNumber();

} /* namespace aura::kernel::input */
