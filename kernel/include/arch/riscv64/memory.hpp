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
#if defined(RISCV_SV48)
        static constexpr unsigned VIRTUAL_ADDRESS_BITS = 48;
#else
        static constexpr unsigned VIRTUAL_ADDRESS_BITS = 39;
#endif

        /// Sv39 exige que les bits 39..63 recopient le bit 38 : une adresse qui
        /// n'est pas ainsi etendue leve une faute de page.
        static constexpr bool CANONICAL_ADDRESSING = true;

        /// Page de 4 Kio, megapage de 2 Mio, gigapage de 1 Gio.
        static constexpr unsigned SMALL_PAGE_SHIFT = 12;
        static constexpr unsigned LARGE_PAGE_SHIFT = 21;
        static constexpr unsigned HUGE_PAGE_SHIFT  = 30;


        /// Comme sur AArch64, aucune memoire ne se trouve sous cette borne : la
        /// RAM de la machine `virt` commence a 2 Gio. La zone reste declaree
        /// pour que le code generique n'ait pas a distinguer les plateformes.
        static constexpr std::uint64_t DMA_LIMIT = 16ull * 1024 * 1024;

        static constexpr std::uint64_t DMA32_LIMIT = 4ull * 1024 * 1024 * 1024;


        /// Decalage entre une adresse physique et l'adresse virtuelle par
        /// laquelle le noyau y accede. Nul tant que le noyau s'execute en
        /// identity mapping ; le jour ou il sera relogé en adressage haut, seule
        /// cette constante changera.
        static constexpr std::uint64_t DIRECT_MAP_BASE = 0;


        /// Sur la machine `virt`, tout ce qui est sous 2 Gio est du peripherique
        /// projete — PLIC, UART, virtio — et la RAM commence juste apres.
        static constexpr std::uint64_t DEVICE_LIMIT = 0x8000'0000;

        static constexpr const char* NAME = "riscv64";
    };

} // namespace riscv64
