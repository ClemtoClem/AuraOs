#pragma once

/**
 * @file preempt.hpp
 * @brief Point de bascule en sortie d'interruption.
 *
 * Le gestionnaire de tick ne commute rien : il lève un drapeau. La commutation
 * attend un point sûr, où la pile d'interruption est entièrement déroulée —
 * commuter depuis le gestionnaire lui-même laisserait un cadre à demi défait.
 *
 * Ce point sûr, c'est la toute fin du répartiteur d'interruptions de chaque
 * architecture, juste avant qu'il ne rende la main à la séquence de retour
 * (`iretq`, `eret`, `sret`). `OnInterruptReturn` y est appelé.
 */

namespace aura::kernel::sched {

    /**
     * @brief Commuter vers un autre fil si un tick l'a demandé.
     *
     * À appeler **uniquement** en sortie d'une interruption matérielle, jamais
     * au milieu d'un traitement ni depuis une exception synchrone. Sans effet
     * si :
     *   - la topologie n'est pas encore construite (amorçage précoce) ;
     *   - l'ordonnanceur du cœur n'est pas en service ;
     *   - aucun réordonnancement n'a été demandé ;
     *   - la préemption est suspendue sur ce cœur (section critique en cours).
     *
     * La commutation elle-même a lieu les interruptions masquées, sur la pile du
     * fil interrompu : au prochain retour vers ce fil, l'exécution reprend ici
     * et la séquence de retour d'interruption se déroule normalement.
     */
    void OnInterruptReturn();

}
 // namespace aura::kernel::sched