#include "memory/vmm/page_fault.hpp"

namespace aura::kernel::memory {

const char* Describe(AccessType access) {
    switch (access) {
    case AccessType::Read:    return "lecture";
    case AccessType::Write:   return "ecriture";
    case AccessType::Execute: return "execution";
    }
    return "acces";
}

const char* Describe(FaultReason reason) {
    switch (reason) {
    case FaultReason::NotPresent:          return "aucune traduction";
    case FaultReason::ProtectionViolation: return "acces interdit par les droits";
    case FaultReason::MalformedEntry:      return "entree de table malformee";
    case FaultReason::Unknown:             return "cause non precisee";
    }
    return "?";
}

} /* namespace aura::kernel::memory */
