/**
 * @file descriptions.cpp
 * @brief Libelles lisibles des enumerations du cœur mémoire.
 *
 * Rassembles dans une seule unite de compilation : ce sont des tables de
 * correspondance sans logique, que rien ne justifie de disperser.
 */
#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_error.hpp"

namespace aura::kernel::memory {

const char* Describe(MemoryError error) {
    switch (error) {
    case MemoryError::OutOfMemory:
         return "mémoire physique épuisée";
    case MemoryError::InvalidAddress:
      return "adresse invalide";
    case MemoryError::AlreadyMapped:
       return "plage déjà mappée";
    case MemoryError::NotMapped:
           return "plage non mappée";
    case MemoryError::InvalidAlignment:
    return "alignement invalide";
    case MemoryError::PermissionDenied:
    return "droits insuffisants";
    case MemoryError::UnsupportedPageSize: return "taille de page non supportée";
    case MemoryError::InvalidRange:
        return "plage invalide";
    case MemoryError::ReservedMemory:
      return "mémoire réservée";
    case MemoryError::InvalidState:
        return "état invalide";
    case MemoryError::NoSpace:
             return "aucune plage libre convenable";
    case MemoryError::NotSupported:
        return "opération non prise en charge";
    case MemoryError::HardwareError:
       return "panne signalée par le matériel";
    case MemoryError::Timeout:
             return "le matériel n'a pas acquitte";
    case MemoryError::Busy:
                return "ressource occupée";
    case MemoryError::InvalidDevice:
       return "périphérique inconnu";
    case MemoryError::NotPresent:
          return "composant absent de la machine";
    case MemoryError::InvalidArgument:
     return "argument invalide";
    }
    return "erreur inconnue";
}

const char* Describe(MemoryPermissions permissions) {
    switch (permissions) {
    case MemoryPermissions::None:
             return "---";
    case MemoryPermissions::Read:
             return "r--";
    case MemoryPermissions::ReadWrite:
        return "rw-";
    case MemoryPermissions::ReadExecute:
      return "r-x";
    case MemoryPermissions::ReadWriteExecute: return "rwx";
    }
    return "???";
}

const char* Describe(MemoryType type) {
    switch (type) {
    case MemoryType::Normal:
         return "normale";
    case MemoryType::WriteBack:
      return "write-back";
    case MemoryType::WriteThrough:   return "write-through";
    case MemoryType::WriteCombining: return "write-combining";
    case MemoryType::Uncached:
       return "non cachée";
    case MemoryType::Device:
         return "périphérique";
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

} /* namespace aura::kernel::memory */
