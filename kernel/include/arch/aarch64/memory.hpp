#pragma once

/**
 * @file memory.hpp
 * @brief Caractéristiques mémoire de l'AArch64, telles que le code générique en
 *        a besoin sans jamais connaître le format des descripteurs.
 */

#include <cstdint>

namespace aarch64 {

    struct MemoryLayout {
        /// Borne haute de l'espace physique. La valeur réellement implémentée est
        /// annoncée par ID_AA64MMFR0_EL1.PARange ; 48 bits est le choix conservateur
        /// retenu à la compilation, commun à toutes les implémentations ARMv8-A.
        static constexpr unsigned PHYSICAL_ADDRESS_BITS = 48;

        /// Bits significatifs d'une adresse virtuelle, soit 64 - T0SZ avec le
        /// T0SZ = 16 programmé dans TCR_EL1.
        static constexpr unsigned VIRTUAL_ADDRESS_BITS = 48;

        /// ARM ne parle pas d'adresses « canoniques » mais le résultat est le
        /// même : TTBR0 couvre la moitié basse, TTBR1 la moitié haute, et rien
        /// entre les deux n'est traduisible.
        static constexpr bool CANONICAL_ADDRESSING = true;

        /// Granule de 4 Kio : blocs de 2 Mio au niveau 2, de 1 Gio au niveau 1.
        static constexpr unsigned SMALL_PAGE_SHIFT = 12;
        static constexpr unsigned LARGE_PAGE_SHIFT = 21;
        static constexpr unsigned HUGE_PAGE_SHIFT  = 30;

        /// Aucune zone DMA basse : la RAM de la machine `virt` commence à 1 Gio,
        /// et rien sous cette borne n'est de la mémoire. La zone existe malgré
        /// tout et se trouvera simplement vide, ce qui évite au code générique
        /// d'avoir à savoir si l'architecture en a une.
        static constexpr std::uint64_t DMA_LIMIT = 16ull * 1024 * 1024;

        /// Certains contrôleurs intégrés restent limités à 32 bits d'adresse.
        static constexpr std::uint64_t DMA32_LIMIT = 4ull * 1024 * 1024 * 1024;

        /// Décalage entre une adresse physique et l'adresse virtuelle par
        /// laquelle le noyau y accède. Nul tant que le noyau s'exécute en
        /// identity mapping ; le jour où il sera relogé en adressage haut, seule
        /// cette constante changera.
        static constexpr std::uint64_t DIRECT_MAP_BASE = 0;

        /// Sur la machine `virt`, tout ce qui est sous 1 Gio est du périphérique
        /// projeté — GIC, PL011, contrôleur PCI — et la RAM commence juste après.
        static constexpr std::uint64_t DEVICE_LIMIT = 0x4000'0000;

        static constexpr const char* NAME = "aarch64";
    };

} // namespace aarch64