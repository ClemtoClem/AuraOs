#pragma once

/**
 * @file shootdown.hpp
 * @brief Invalidation de tampon de traduction entre cœurs.
 *
 * ## Pourquoi c'est une condition de correction, et non une optimisation
 *
 * Tant qu'un seul cœur s'exécutait, invalider localement suffisait[cite: 60]. Depuis que
 * plusieurs cœurs partagent les tables du noyau, toute modification non
 * propagée laisse les autres traduire par une entrée périmée[cite: 60]. Rendre une trame
 * à l'allocateur pendant qu'un autre cœur la traduit encore, c'est lui donner
 * le droit d'écrire dans ce qui sera bientôt autre chose[cite: 60].
 *
 * L'émetteur **attend** donc les accusés de réception[cite: 60]. Sans cette attente, la
 * fonction ne garantirait rien : elle ne ferait qu’espérer[cite: 60].
 *
 * ## Le piège de l'interblocage
 *
 * Un cœur qui attend un verrou le fait avec les interruptions masquées[cite: 60]. S'il
 * ne répond pas à la demande d'invalidation pendant ce temps, et que le détenteur
 * du verrou attend justement sa réponse, les deux tournent indéfiniment[cite: 60].
 *
 * C'est pourquoi la boucle d'attente des verrous appelle `ServiceIpi` par le
 * crochet de `memory::SetSpinHook` : un cœur qui patiente traite ce qu'on lui
 * demande[cite: 60]. Le cycle est fermé là, et nulle part ailleurs[cite: 60].
 */

#include <cstdint>

#include "memory/core/range.hpp"

namespace kernel {

    /**
     * @brief Invalide une plage sur tous les cœurs en ligne, et attend.
     *
     * @post Aucun cœur ne traduit plus cette plage par une entrée antérieure à
     *       l'appel[cite: 60]. L'appelant peut recycler les trames en toute sûreté[cite: 60].
     */
    void ShootdownRange(memory::VirtualRange range);

    /// Invalide tout, sur tous les cœurs. Employé au changement de contexte[cite: 60].
    void ShootdownAll();

    /// Met en service le mécanisme. À appeler une fois, après les IPI[cite: 60].
    void InitialiseShootdown();

    /// Nombre d'invalidations distantes traitées, pour les diagnostics[cite: 60].
    [[nodiscard]] std::uint64_t ShootdownCount();

} /* namespace kernel */