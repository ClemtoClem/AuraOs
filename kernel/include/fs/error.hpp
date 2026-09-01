#pragma once

/**
 * @brief Erreurs du système de fichiers.
 *
 * Distinctes de MemoryError a dessein : « le fichier n'existe pas » et « le tas
 * est epuise » n'ont ni la meme cause ni le meme traitement, et les melanger
 * obligerait chaque appelant a filtrer celles qui ne le concernent pas.
 */

#include <cstdint>

#include "lib/result.hpp"

namespace kernel::fs {

    enum class FsError : std::uint8_t {
        /// Aucun noeud a ce chemin.
        NotFound,
        /// Un nœud existe deja sous ce nom.
        AlreadyExists,
        /// L'operation exige un repertoire et a recu autre chose.
        NotADirectory,
        /// L'operation exige un fichier et a recu autre chose.
        IsADirectory,
        /// Chemin mal forme, trop profond, ou composant trop long.
        InvalidPath,
        /// Repertoire non vide, alors que l'operation exige qu'il le soit.
        NotEmpty,
        /// Le système de fichiers a atteint son quota, ou le tas est epuise.
        NoSpace,
        /// Aucun système de fichiers monte ne couvre ce chemin.
        NotMounted,
        /// Un système de fichiers est deja monte a cet endroit.
        AlreadyMounted,
        /// L'operation n'est pas permise par le mode d'ouverture ou les droits.
        PermissionDenied,
        /// Le pilote ne sait pas faire — un tmpfs n'a pas de liens symboliques.
        NotSupported,
        /// Etat incoherent : système de fichiers non initialise, descripteur mort.
        InvalidState,
    };

    /// Message lisible, pour les diagnostics et le shell.
    const char* Describe(FsError error);

    template <typename T>
    using FsResult = lib::Result<T, FsError>;

    using FsStatus = lib::Result<void, FsError>;

} /* namespace kernel::fs */
