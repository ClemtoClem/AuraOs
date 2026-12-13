#include "fs/path.hpp"

namespace aura::kernel::fs {

const char* Describe(FsError error) {
    switch (error) {
    case FsError::NotFound:         return "chemin introuvable";
    case FsError::AlreadyExists:    return "existe deja";
    case FsError::NotADirectory:    return "n'est pas un repertoire";
    case FsError::IsADirectory:     return "est un repertoire";
    case FsError::InvalidPath:      return "chemin invalide";
    case FsError::NotEmpty:         return "repertoire non vide";
    case FsError::NoSpace:          return "plus de place";
    case FsError::NotMounted:       return "aucun systeme de fichiers monte";
    case FsError::AlreadyMounted:   return "deja monte";
    case FsError::PermissionDenied: return "operation interdite";
    case FsError::NotSupported:     return "operation non prise en charge";
    case FsError::InvalidState:     return "etat incoherent";
    case FsError::NoDevice:         return "peripherique absent";
    case FsError::IoError:          return "erreur d'entree-sortie";
    case FsError::InvalidArgument:  return "argument invalide";
    }
    return "?";
}

FsStatus Normalise(PathView path, NormalisedPath& result) {
    result.m_count = 0;

    for (lib::StringView component : path) {
        if (component.IsEmpty()) {
            continue;
        }
        if (component.GetLength() > MAX_NAME) {
            return lib::Err(FsError::InvalidPath);
        }

        if (component == lib::StringView{".."}) {
            // Remonter depuis la racine y reste : sans cette regle, « /../etc »
            // sortirait du montage.
            if (result.m_count > 0) {
                --result.m_count;
            }
            continue;
        }

        if (result.m_count >= MAX_DEPTH) {
            return lib::Err(FsError::InvalidPath);
        }
        result.m_components[result.m_count++] = component;
    }

    return {};
}

} /* namespace aura::kernel::fs */
