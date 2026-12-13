#pragma once

/**
 * @file shootdown.hpp
 * @brief Invalidation de tampon de traduction entre cœurs.
 *
 * ## Pourquoi c'est une condition de correction, et non une optimisation
 *
 * Tant qu'un seul cœur s'exécutait, invalider localement suffisait. Depuis que
 * plusieurs cœurs partagent les tables du noyau, toute modification non
 * propagée laisse les autres traduire par une entrée périmée. Rendre une trame
 * à l'allocateur pendant qu'un autre cœur la traduit encore, c'est lui donner
 * le droit d'écrire dans ce qui sera bientôt autre chose.
 *
 * L'émetteur **attend** donc les accusés de réception. Sans cette attente, la
 * fonction ne garantirait rien : elle ne ferait qu’espérer.
 *
 * ## Le piège de l'interblocage
 *
 * Un cœur qui attend un verrou le fait avec les interruptions masquées. S'il
 * ne répond pas à la demande d'invalidation pendant ce temps, et que le détenteur
 * du verrou attend justement sa réponse, les deux tournent indéfiniment.
 *
 * C'est pourquoi la boucle d'attente des verrous appelle `ServiceIpi` par le
 * crochet de `memory::SetSpinHook` : un cœur qui patiente traite ce qu'on lui
 * demande. Le cycle est fermé là, et nulle part ailleurs.
 */

#include <cstdint>

#include "memory/core/range.hpp"

namespace aura::kernel {

    /**
     * @brief Invalide une plage sur tous les cœurs en ligne, et attend.
     *
     * @post Aucun cœur ne traduit plus cette plage par une entrée antérieure à
     *       l'appel. L'appelant peut recycler les trames en toute sûreté.
     */
    void ShootdownRange(memory::VirtualRange range);

    /// Invalide tout, sur tous les cœurs. Employé au changement de contexte.
    void ShootdownAll();

    /// Met en service le mécanisme. À appeler une fois, après les IPI.
    void InitialiseShootdown();

    /// Nombre d'invalidations distantes traitées, pour les diagnostics.
    [[nodiscard]] std::uint64_t ShootdownCount();

} /* namespace aura::kernel */