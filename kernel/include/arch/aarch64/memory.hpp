#pragma once

/**
 * @brief Caracteristiques memoire de l'AArch64, telles que le code generique en
 *        a besoin sans jamais connaitre le format des descripteurs.
 */

#include <cstdint>

namespace aarch64 {

    struct MemoryLayout {
        /// Borne haute de l'espace physique. La valeur reellement implementee est
        /// annoncee par ID_AA64MMFR0_EL1.PARange ; 48 bits est le choix conservateur
        /// retenu a la compilation, commun a toutes les implementations ARMv8-A.
        static constexpr unsigned PHYSICAL_ADDRESS_BITS = 48;

        /// Bits significatifs d'une adresse virtuelle, soit 64 - T0SZ avec le
        /// T0SZ = 16 programme dans TCR_EL1.
        static constexpr unsigned VIRTUAL_ADDRESS_BITS = 48;

        /// ARM ne parle pas d'adresses « canoniques » mais le resultat est le
        /// meme : TTBR0 couvre la moitie basse, TTBR1 la moitie haute, et rien
        /// entre les deux n'est traduisible.
        static constexpr bool CANONICAL_ADDRESSING = true;

        /// Granule de 4 Kio : blocs de 2 Mio au niveau 2, de 1 Gio au niveau 1.
        static constexpr unsigned SMALL_PAGE_SHIFT = 12;
        static constexpr unsigned LARGE_PAGE_SHIFT = 21;
        static constexpr unsigned HUGE_PAGE_SHIFT  = 30;

        static constexpr const char* NAME = "aarch64";
    };

} // namespace aarch64
