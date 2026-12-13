#pragma once

/**
 * @file statistics.hpp
 * @brief Compteurs d'activite tenus par chaque coeur.
 *
 * Les points de comptage sont peu nombreux et sans verrou : chaque coeur met a
 * jour son propre `CpuLocal`. Le moniteur systeme lit l'instantane par l'appel
 * `CpuStats`.
 */

namespace aura::kernel::cpu {

    /// Une interruption (materielle, IPI ou minuterie) vient d'etre livree.
    void NoteInterrupt();

    /// Une commutation de contexte vient d'avoir lieu sur ce coeur.
    void NoteContextSwitch();

    /// Un tick s'est ecoule dans le fil de repos.
    void NoteIdleTick();

} /* namespace aura::kernel::cpu */
