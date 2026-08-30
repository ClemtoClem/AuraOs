#pragma once

/**
 * @brief Caracteristiques memoire du RISC-V 64, telles que le code generique en
 *        a besoin sans jamais connaitre le format des entrees de table.
 */

#include <cstdint>

namespace riscv64 {

    struct MemoryLayout {
        /// Sv39 porte un PPN de 44 bits, soit 56 bits d'adresse physique.
        static constexpr unsigned PHYSICAL_ADDRESS_BITS = 56;

        /// Sv39 : 39 bits d'adresse virtuelle. C'est la difference la plus
        /// visible avec les deux autres architectures, et la raison pour laquelle
        /// cette borne ne doit jamais etre codee en dur a 48.
        static constexpr unsigned VIRTUAL_ADDRESS_BITS = 39;

        /// Sv39 exige que les bits 39..63 recopient le bit 38 : une adresse qui
        /// n'est pas ainsi etendue leve une faute de page.
        static constexpr bool CANONICAL_ADDRESSING = true;

        /// Page de 4 Kio, megapage de 2 Mio, gigapage de 1 Gio.
        static constexpr unsigned SMALL_PAGE_SHIFT = 12;
        static constexpr unsigned LARGE_PAGE_SHIFT = 21;
        static constexpr unsigned HUGE_PAGE_SHIFT  = 30;

        static constexpr const char* NAME = "riscv64";
    };

} // namespace riscv64
