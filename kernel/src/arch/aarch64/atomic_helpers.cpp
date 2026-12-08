/**
 * @file atomic_helpers.cpp
 * @brief Helpers de GCC pour les atomiques ARMv8.0.
 *
 * GCC compile pour ARMv8.0 sans LSE, mais émet malgré tout des appels aux
 * routines d'« outline atomics » de libgcc pour les opérations acquire/release.
 * Un noyau freestanding ne lie pas libgcc : ces routines sont fournies ici avec
 * le couple LL/SC de la base ARMv8. Elles utilisent `ldaxr`/`stlxr` pour toutes
 * les variantes, ce qui est plus fort que nécessaire mais correct, et évite
 * d'avoir à dépendre d'un runtime de compilateur.
 *
 * Aucune de ces fonctions n'est appelée directement par le noyau : elles
 * satisfont l'ABI des builtins `__atomic_*` du compilateur.
 */

#include <cstdint>

namespace {

    template <typename T>
    [[nodiscard]] T LoadAcquire(T* pointer) {
        T value;
        if constexpr (sizeof(T) == 4) {
            asm volatile("ldaxr %w0, [%1]" : "=&r"(value) : "r"(pointer) : "memory");
        } else {
            asm volatile("ldaxr %0, [%1]" : "=&r"(value) : "r"(pointer) : "memory");
        }
        return value;
    }

    template <typename T>
    [[nodiscard]] bool StoreExclusive(T* pointer, T value) {
        std::uint32_t status = 1;
        if constexpr (sizeof(T) == 4) {
            asm volatile("stlxr %w0, %w1, [%2]"
                         : "=&r"(status)
                         : "r"(value), "r"(pointer)
                         : "memory");
        } else {
            asm volatile("stlxr %w0, %1, [%2]"
                         : "=&r"(status)
                         : "r"(value), "r"(pointer)
                         : "memory");
        }
        return status == 0;
    }

    template <typename T, typename Operation>
    [[nodiscard]] T Update(T* pointer, Operation operation) {
        T old = T{};
        for (;;) {
            old = LoadAcquire(pointer);
            if (StoreExclusive(pointer, operation(old))) {
                return old;
            }
        }
    }

} /* namespace */

extern "C" {

std::uint32_t __aarch64_ldadd4_relax(std::uint32_t value, std::uint32_t* pointer) {
    return Update(pointer, [value](std::uint32_t old) { return old + value; });
}

std::uint32_t __aarch64_ldadd4_acq_rel(std::uint32_t value, std::uint32_t* pointer) {
    return Update(pointer, [value](std::uint32_t old) { return old + value; });
}

std::uint32_t __aarch64_ldadd4_rel(std::uint32_t value, std::uint32_t* pointer) {
    return Update(pointer, [value](std::uint32_t old) { return old + value; });
}

std::uint64_t __aarch64_ldadd8_relax(std::uint64_t value, std::uint64_t* pointer) {
    return Update(pointer, [value](std::uint64_t old) { return old + value; });
}

std::uint64_t __aarch64_ldadd8_acq_rel(std::uint64_t value, std::uint64_t* pointer) {
    return Update(pointer, [value](std::uint64_t old) { return old + value; });
}

std::uint64_t __aarch64_ldadd8_rel(std::uint64_t value, std::uint64_t* pointer) {
    return Update(pointer, [value](std::uint64_t old) { return old + value; });
}

std::uint32_t __aarch64_swp4_acq(std::uint32_t value, std::uint32_t* pointer) {
    return Update(pointer, [value](std::uint32_t) { return value; });
}

std::uint64_t __aarch64_swp8_acq_rel(std::uint64_t value, std::uint64_t* pointer) {
    return Update(pointer, [value](std::uint64_t) { return value; });
}

std::uint32_t __aarch64_ldclr4_acq_rel(std::uint32_t mask,
                                       std::uint32_t* pointer) {
    return Update(pointer, [mask](std::uint32_t old) { return old & ~mask; });
}

std::uint32_t __aarch64_ldset4_acq_rel(std::uint32_t mask,
                                       std::uint32_t* pointer) {
    return Update(pointer, [mask](std::uint32_t old) { return old | mask; });
}

std::uint32_t __aarch64_ldeor4_acq_rel(std::uint32_t mask,
                                       std::uint32_t* pointer) {
    return Update(pointer, [mask](std::uint32_t old) { return old ^ mask; });
}

std::uint64_t __aarch64_cas8_acq_rel(std::uint64_t expected,
                                     std::uint64_t desired,
                                     std::uint64_t* pointer) {
    std::uint64_t old = LoadAcquire(pointer);
    for (;;) {
        if (old != expected) {
            return old;
        }
        if (StoreExclusive(pointer, desired)) {
            return old;
        }
        old = LoadAcquire(pointer);
    }
}

} /* extern "C" */
