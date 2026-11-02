#include "sbi.hpp"

namespace riscv64::SBI {

namespace {

    /// Fonctions de l'extension BASE (0x10).
    constexpr std::uint64_t BASE_GET_SPEC_VERSION   = 0;
    constexpr std::uint64_t BASE_GET_IMPL_ID        = 1;
    constexpr std::uint64_t BASE_PROBE_EXTENSION    = 3;

    /// Fonctions de l'extension TIME.
    constexpr std::uint64_t TIME_SET_TIMER = 0;

    /// Fonctions de l'extension SRST.
    constexpr std::uint64_t SRST_SYSTEM_RESET = 0;
    constexpr std::uint64_t SRST_TYPE_SHUTDOWN = 0;
    constexpr std::uint64_t SRST_REASON_NONE   = 0;

} /* namespace */

Result Call(std::uint64_t extension, std::uint64_t function,
            std::uint64_t arg0, std::uint64_t arg1, std::uint64_t arg2) {
    // La convention SBI calque celle des appels de fonction : les arguments sont
    // dans a0..a5, l'extension dans a7 et la fonction dans a6. `ecall` bascule
    // en mode machine, où le firmware prend le relais.
    register std::uint64_t a0 asm("a0") = arg0;
    register std::uint64_t a1 asm("a1") = arg1;
    register std::uint64_t a2 asm("a2") = arg2;
    register std::uint64_t a6 asm("a6") = function;
    register std::uint64_t a7 asm("a7") = extension;

    asm volatile("ecall"
                 : "+r"(a0), "+r"(a1)
                 : "r"(a2), "r"(a6), "r"(a7)
                 : "memory");

    return Result{static_cast<long>(a0), static_cast<long>(a1)};
}

bool SetTimer(std::uint64_t absolute_time) {
    const Result result = Call(EXTENSION_TIME, TIME_SET_TIMER, absolute_time);
    if (result.Ok()) {
        return true;
    }

    // Les firmwares antérieurs à la SBI 0.2 n'exposent que l'appel hérité, dont
    // l'identifiant d'extension est directement celui de la fonction.
    return Call(LEGACY_SET_TIMER, 0, absolute_time).Ok();
}

std::uint64_t SpecificationVersion(void) {
    const Result result = Call(EXTENSION_BASE, BASE_GET_SPEC_VERSION);
    return result.Ok() ? static_cast<std::uint64_t>(result.value) : 0;
}

std::uint64_t ImplementationId(void) {
    const Result result = Call(EXTENSION_BASE, BASE_GET_IMPL_ID);
    return result.Ok() ? static_cast<std::uint64_t>(result.value) : 0;
}

const char* ImplementationName(void) {
    switch (ImplementationId()) {
        case 0:  return "Berkeley Boot Loader";
        case 1:  return "OpenSBI";
        case 2:  return "Xvisor";
        case 3:  return "KVM";
        case 4:  return "RustSBI";
        case 5:  return "Diosix";
        case 6:  return "Coffer";
        default: return "firmware SBI";
    }
}

bool ProbeExtension(std::uint64_t extension) {
    const Result result = Call(EXTENSION_BASE, BASE_PROBE_EXTENSION, extension);
    return result.Ok() && result.value != 0;
}

void Shutdown(void) {
    Call(EXTENSION_SRST, SRST_SYSTEM_RESET, SRST_TYPE_SHUTDOWN, SRST_REASON_NONE);

    // Extension SRST absente : on retombe sur l'appel hérité (extension 0x08).
    Call(0x08, 0);

    // Le firmware n'a pas obtempéré : il ne reste qu'à figer le cœur.
    for (;;) {
        asm volatile("wfi");
    }
}

} /* namespace riscv64::SBI */