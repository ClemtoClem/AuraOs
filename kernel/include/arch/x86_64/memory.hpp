#pragma once

/**
 * @brief Caracteristiques memoire du x86_64, telles que le code generique en a
 *        besoin sans jamais connaitre le format des tables de pages.
 */

#include <cstdint>

namespace x86_64 {

    struct MemoryLayout {
        /// Bits significatifs d'une adresse physique. La pagination a 4 niveaux
        /// porte 52 bits de PPN, meme si aucun processeur actuel ne les cable tous.
        static constexpr unsigned PHYSICAL_ADDRESS_BITS = 52;

        /// Bits significatifs d'une adresse virtuelle (57 avec LA57, non active).
        static constexpr unsigned VIRTUAL_ADDRESS_BITS = 48;

        /// Le processeur exige des adresses virtuelles *canoniques* : les bits
        /// au-dela de VIRTUAL_ADDRESS_BITS doivent recopier le bit de poids fort.
        /// Un acces à une adresse non canonique leve #GP et non une faute de page.
        static constexpr bool CANONICAL_ADDRESSING = true;

        /// Tailles de page, exprimees en log2. 4 Kio, 2 Mio et 1 Gio.
        static constexpr unsigned SMALL_PAGE_SHIFT = 12;
        static constexpr unsigned LARGE_PAGE_SHIFT = 21;
        static constexpr unsigned HUGE_PAGE_SHIFT  = 30;


        /// Borne haute de la zone DMA historique : les controleurs ISA ne
        /// savent adresser que 24 bits. Anachronique, mais le materiel emule
        /// par QEMU comme les vraies cartes en heritent encore.
        static constexpr std::uint64_t DMA_LIMIT = 16ull * 1024 * 1024;

        /// Borne haute de la zone DMA 32 bits : beaucoup de peripheriques PCI
        /// n'ont que 32 bits d'adresse de bus.
        static constexpr std::uint64_t DMA32_LIMIT = 4ull * 1024 * 1024 * 1024;


        /// Decalage entre une adresse physique et l'adresse virtuelle par
        /// laquelle le noyau y accede. Nul tant que le noyau s'execute en
        /// identity mapping ; le jour ou il sera relogé en adressage haut, seule
        /// cette constante changera.
        static constexpr std::uint64_t DIRECT_MAP_BASE = 0;


        /// Sous cette borne se trouvent les peripheriques projetes en memoire :
        /// tampon VGA a 0xB8000, zone BIOS, tables du firmware. La memoire
        /// utilisable au-dela est decrite par la carte du chargeur.
        static constexpr std::uint64_t DEVICE_LIMIT = 0x0010'0000;

        /// Nom lisible, pour les messages de diagnostic.
        static constexpr const char* NAME = "x86_64";
    };

} // namespace x86_64
