#pragma once

/**
 * @brief Types communs aux tables de traduction.
 */

#include <cstdint>

#include "arch/current.hpp"
#include "memory/core/address.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Racine d'un espace de traduction.
     *
     * Les trois architectures rangent la même chose dans leur registre de
     * traduction : l'adresse physique de la table racine. Seul l'ASID diffère —
     * absent sur x86_64 sans PCID, présent sur AArch64 et RISC-V — et il est
     * porté ici pour que le code générique n'ait pas à savoir lequel en dispose.
     */
    struct PageTableRoot {
        PhysicalAddress physical{};

        // Identifiant d'espace d'adressage. Zéro pour l'espace noyau.
        std::uint16_t asid = 0;

        [[nodiscard]] constexpr bool IsNull() const { return physical.IsNull(); }

        [[nodiscard]] constexpr bool operator==(const PageTableRoot&) const = default;
    };

    /**
     * @brief Adresse virtuelle par laquelle le noyau accède à une trame physique.
     *
     * Les tables de traduction doivent être lisibles et modifiables par le noyau
     * lui-même : il lui faut donc une façon d'atteindre n'importe quelle trame.
     * Tant que le noyau s'exécute en identity mapping, la conversion est
     * l'identité ; elle deviendra un décalage constant lorsqu'il sera relogé en
     * adressage haut, et c'est le seul endroit à changer.
     */
    [[nodiscard]] inline VirtualAddress DirectMap(PhysicalAddress address) {
        return VirtualAddress{arch::Memory::DIRECT_MAP_BASE + address.Value()};
    }

    // Pointeur utilisable sur le contenu d'une trame physique.
    template <typename T>
    [[nodiscard]] inline T* DirectPointer(PhysicalAddress address) {
        return reinterpret_cast<T*>(static_cast<std::uintptr_t>(DirectMap(address).Value()));
    }

} /* namespace aura::kernel::memory */