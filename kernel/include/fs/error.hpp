#pragma once

/**
 * @file error.hpp
 * @brief Erreurs du système de fichiers.
 *
 * Distinctes de `MemoryError` à dessein : « le fichier n'existe pas » et « le tas
 * est épuisé » n'ont ni la même cause ni le même traitement, et les mélanger
 * obligerait chaque appelant à filtrer celles qui ne le concernent pas.
 */

#include <cstdint>

#include "lib/result.hpp"

namespace aura::kernel::fs {

    enum class FsError : std::uint8_t {
        NotFound,           /// Aucun nœud à ce chemin.
        AlreadyExists,      /// Un nœud existe déjà sous ce nom.    
        NotADirectory,      /// L'opération exige un répertoire et a reçu autre chose.   
        IsADirectory,       /// L'opération exige un fichier et a reçu autre chose.
        InvalidPath,        /// Chemin mal formé, trop profond, ou composant trop long.
        NotEmpty,           /// Répertoire non vide, alors que l'opération exige qu'il le soit.
        NoSpace,            /// Le système de fichiers a atteint son quota, ou le tas est épuisé.
        NotMounted,         /// Aucun système de fichiers monté ne couvre ce chemin.
        AlreadyMounted,     /// Un système de fichiers est déjà monté à cet endroit.
        PermissionDenied,   /// L'opération n'est pas permise par le mode d'ouverture ou les droits.
        NotSupported,       /// Le pilote ne sait pas faire — un tmpfs n'a pas de liens symboliques.
        InvalidState,       /// État incohérent : système de fichiers non initialisé, descripteur mort.
        NoDevice,           /// Le nœud désigne un périphérique absent : retiré, ou son pilote détaché.
        IoError,            /// Le périphérique a échoué pendant le transfert.
        InvalidArgument,    /// Paramètre refusé : accès non aligné à un périphérique de bloc.
    };

    /// Message lisible, pour les diagnostics et le shell.
    const char* Describe(FsError error);

    template <typename T>
    using FsResult = lib::Result<T, FsError>;

    using FsStatus = lib::Result<void, FsError>;

}
 // namespace aura::kernel::fs