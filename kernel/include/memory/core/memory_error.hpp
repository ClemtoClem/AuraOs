#pragma once

/**
 * @brief Erreurs du sous-système mémoire.
 *
 * Le noyau est compilé en -fno-exceptions : ces valeurs voyagent dans un
 * Result<T, MemoryError>. L'énumération est volontairement fermée et courte —
 * chaque valeur correspond à une décision différente de l'appelant, et non à une
 * nuance de diagnostic.
 */

#include <cstdint>

#include "lib/result.hpp"

namespace aura::kernel::memory {

    enum class MemoryError : std::uint8_t {
        // Plus aucune trame disponible dans la zone demandée.
        OutOfMemory,

        // Adresse hors des bits significatifs, ou non canonique.
        InvalidAddress,

        // La plage virtuelle porte déjà une traduction.
        AlreadyMapped,

        // La plage virtuelle n'en porte aucune.
        NotMapped,

        // Adresse ou taille non alignée sur la granularité exigée.
        InvalidAlignment,

        // Les droits demandés dépassent ceux du mappage existant.
        PermissionDenied,

        // L'architecture ne sait pas mapper une page de cette taille.
        UnsupportedPageSize,

        // Plage vide, inversée, ou débordant l'espace d'adressage.
        InvalidRange,

        // La mémoire visée est réservée et ne peut pas être distribuée.
        ReservedMemory,

        // L'opération n'a pas de sens dans l'état courant du sous-système.
        InvalidState,

        // Aucune plage libre ne satisfait les contraintes demandées.
        NoSpace,

        // L'opération est prévue par l'abstraction mais pas par cette
        // implémentation : un support de fichier sans système de fichiers, une
        // éviction sans périphérique d'échange.
        NotSupported,

        // --- Échecs propres au matériel ---
        //
        // Les valeurs ci-dessus décrivent des erreurs de *programme* : une
        // adresse mal calculée, une plage déjà prise. Un périphérique en
        // introduit d'une autre nature, qu'aucune d'elles ne sait exprimer — le
        // matériel peut ne pas répondre, refuser, ou n'être tout simplement pas
        // là. Les confondre avec les précédentes ferait chercher un bogue là où
        // il n'y a qu'une machine différente.

        // Le matériel signale une panne : bit d'erreur posé, faute rapportée.
        HardwareError,

        // Le matériel n'a pas acquitté dans le délai accordé.
        Timeout,

        // La ressource est occupée ; réimplanter / réessayer plus tard a un sens.
        Busy,

        // Le périphérique désigné n'existe pas, ou n'est pas rattachable.
        InvalidDevice,

        // Le composant attendu est absent de cette machine.
        NotPresent,

        // Un argument n'a pas de sens : des droits vides, un compte nul là où
        // l'opération n'aurait alors rien à faire. Distinct d'InvalidRange, qui
        // ne parle que de bornes.
        InvalidArgument,
    };

    // Message lisible, pour les diagnostics et les paniques.
    const char* Describe(MemoryError error);

    // Raccourci : la quasi-totalité du sous-système renvoie cette forme.
    template <typename T>
    using MemoryResult = lib::Result<T, MemoryError>;

    // Opération sans valeur de retour : elle réussit ou échoue.
    using MemoryStatus = lib::Result<void, MemoryError>;

}
 // namespace aura::kernel::memory