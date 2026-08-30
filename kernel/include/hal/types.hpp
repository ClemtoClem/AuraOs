#pragma once

/**
 * @brief Types fondamentaux partages par toute la HAL.
 */

#include <cstddef>
#include <cstdint>

namespace HAL {

    /// Adresse physique (telle que vue par le bus memoire).
    using PhysAddr = std::uint64_t;

    /// Adresse virtuelle (telle que vue par le coeur d'execution apres la MMU).
    using VirtAddr = std::uintptr_t;

    /// Taille d'une page de traduction (4 Kio sur x86_64 comme sur AArch64 en granule 4K).
    constexpr std::size_t PAGE_SIZE  = 4096;
    constexpr std::size_t PAGE_SHIFT = 12;

    /// Arrondi `value` au multiple inferieur / superieur de `alignment` (puissance de 2).
    constexpr std::uint64_t AlignDown(std::uint64_t value, std::uint64_t alignment) {
        return value & ~(alignment - 1);
    }

    constexpr std::uint64_t AlignUp(std::uint64_t value, std::uint64_t alignment) {
        return AlignDown(value + alignment - 1, alignment);
    }

    /// Identifiant de l'architecture compilee, expose a l'OS.
    enum class Architecture {
        Unknown,
        X86_64,
        AArch64,
        RiscV64,
    };

    /// @returns L'architecture pour laquelle ce noyau a ete compile.
    Architecture CurrentArchitecture();

    /// @returns Le nom lisible de l'architecture courante ("x86_64", "aarch64", ...).
    const char* ArchitectureName();

} /* namespace HAL */
