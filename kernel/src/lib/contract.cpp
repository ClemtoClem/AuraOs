#include "lib/contract.hpp"

#include "kernel/panic.hpp"

namespace kernel::lib {

void ContractViolation(const char* what, const char* file, int line) {
    Panic("Contrat rompu : %s (%s:%d)", what, file, line);
}

} /* namespace kernel::lib */
