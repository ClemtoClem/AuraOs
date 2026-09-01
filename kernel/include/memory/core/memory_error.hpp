#pragma once

/**
 * @brief Erreurs du sous-systeme memoire.
 *
 * Le noyau est compile en -fno-exceptions : ces valeurs voyagent dans un
 * Result<T, MemoryError>. L'enumeration est volontairement fermee et courte —
 * chaque valeur correspond a une decision differente de l'appelant, et non a une
 * nuance de diagnostic.
 */

#include <cstdint>

#include "lib/result.hpp"

namespace kernel::memory {

    enum class MemoryError : std::uint8_t {
        /// Plus aucune trame disponible dans la zone demandee.
        OutOfMemory,
        /// Adresse hors des bits significatifs, ou non canonique.
        InvalidAddress,
        /// La plage virtuelle porte deja une traduction.
        AlreadyMapped,
        /// La plage virtuelle n'en porte aucune.
        NotMapped,
        /// Adresse ou taille non alignee sur la granularite exigee.
        InvalidAlignment,
        /// Les droits demandes depassent ceux du mappage existant.
        PermissionDenied,
        /// L'architecture ne sait pas mapper une page de cette taille.
        UnsupportedPageSize,
        /// Plage vide, inversee, ou debordant l'espace d'adressage.
        InvalidRange,
        /// La memoire visee est reservee et ne peut pas etre distribuee.
        ReservedMemory,
        /// L'operation n'a pas de sens dans l'etat courant du sous-systeme.
        InvalidState,
        /// Aucune plage libre ne satisfait les contraintes demandees.
        NoSpace,
        /// L'operation est prevue par l'abstraction mais pas par cette
        /// implementation : un support de fichier sans systeme de fichiers, une
        /// eviction sans peripherique d'echange.
        NotSupported,
    };

    /// Message lisible, pour les diagnostics et les paniques.
    const char* Describe(MemoryError error);

    /// Raccourci : la quasi-totalite du sous-systeme renvoie cette forme.
    template <typename T>
    using MemoryResult = lib::Result<T, MemoryError>;

    /// Operation sans valeur de retour : elle reussit ou echoue.
    using MemoryStatus = lib::Result<void, MemoryError>;

} /* namespace kernel::memory */
