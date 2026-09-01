/**
 * @file descriptions.cpp
 * @brief Libelles lisibles des enumerations du coeur memoire.
 *
 * Rassembles dans une seule unite de compilation : ce sont des tables de
 * correspondance sans logique, que rien ne justifie de disperser.
 */

#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_error.hpp"

namespace kernel::memory {

const char* Describe(MemoryError error) {
    switch (error) {
    case MemoryError::OutOfMemory:         return "memoire physique epuisee";
    case MemoryError::InvalidAddress:      return "adresse invalide";
    case MemoryError::AlreadyMapped:       return "plage deja mappee";
    case MemoryError::NotMapped:           return "plage non mappee";
    case MemoryError::InvalidAlignment:    return "alignement invalide";
    case MemoryError::PermissionDenied:    return "droits insuffisants";
    case MemoryError::UnsupportedPageSize: return "taille de page non supportee";
    case MemoryError::InvalidRange:        return "plage invalide";
    case MemoryError::ReservedMemory:      return "memoire reservee";
    case MemoryError::InvalidState:        return "etat invalide";
    case MemoryError::NoSpace:             return "aucune plage libre convenable";
    case MemoryError::NotSupported:        return "operation non prise en charge";
    }
    return "erreur inconnue";
}

const char* Describe(MemoryPermissions permissions) {
    switch (permissions) {
    case MemoryPermissions::None:             return "---";
    case MemoryPermissions::Read:             return "r--";
    case MemoryPermissions::ReadWrite:        return "rw-";
    case MemoryPermissions::ReadExecute:      return "r-x";
    case MemoryPermissions::ReadWriteExecute: return "rwx";
    }
    return "???";
}

const char* Describe(MemoryType type) {
    switch (type) {
    case MemoryType::Normal:         return "normale";
    case MemoryType::WriteBack:      return "write-back";
    case MemoryType::WriteThrough:   return "write-through";
    case MemoryType::WriteCombining: return "write-combining";
    case MemoryType::Uncached:       return "non cachee";
    case MemoryType::Device:         return "peripherique";
    }
    return "inconnue";
}

const char* Describe(Privilege privilege) {
    switch (privilege) {
    case Privilege::Kernel: return "noyau";
    case Privilege::User:   return "utilisateur";
    }
    return "inconnu";
}

} /* namespace kernel::memory */
