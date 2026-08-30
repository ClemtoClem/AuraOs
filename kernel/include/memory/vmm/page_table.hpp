#pragma once

/**
 * @brief Types communs aux tables de traduction.
 */

#include <cstdint>

#include "arch/current.hpp"
#include "memory/core/address.hpp"

namespace kernel::memory {

    /**
     * @brief Racine d'un espace de traduction.
     *
     * Les trois architectures rangent la meme chose dans leur registre de
     * traduction : l'adresse physique de la table racine. Seul l'ASID differe —
     * absent sur x86_64 sans PCID, present sur AArch64 et RISC-V — et il est
     * porte ici pour que le code generique n'ait pas a savoir lequel en dispose.
     */
    struct PageTableRoot {
        PhysicalAddress physical{};

        /// Identifiant d'espace d'adressage. Zero pour l'espace noyau.
        std::uint16_t asid = 0;

        [[nodiscard]] constexpr bool IsNull() const { return physical.IsNull(); }

        [[nodiscard]] constexpr bool operator==(const PageTableRoot&) const = default;
    };

    /**
     * @brief Adresse virtuelle par laquelle le noyau accede a une trame physique.
     *
     * Les tables de traduction doivent etre lisibles et modifiables par le noyau
     * lui-meme : il lui faut donc une facon d'atteindre n'importe quelle trame.
     * Tant que le noyau s'execute en identity mapping, la conversion est
     * l'identite ; elle deviendra un decalage constant lorsqu'il sera reloge en
     * adressage haut, et c'est le seul endroit a changer.
     */
    [[nodiscard]] inline VirtualAddress DirectMap(PhysicalAddress address) {
        return VirtualAddress{arch::Memory::DIRECT_MAP_BASE + address.Value()};
    }

    /// Pointeur utilisable sur le contenu d'une trame physique.
    template <typename T>
    [[nodiscard]] inline T* DirectPointer(PhysicalAddress address) {
        return reinterpret_cast<T*>(static_cast<std::uintptr_t>(DirectMap(address).Value()));
    }

} /* namespace kernel::memory */
