#pragma once

#include <cstdint>

namespace x86_64 {

    // ====================================================
    // STRUCTURES DES POINTEURS (GDTR / IDTR)
    // ====================================================
    
    // Structure utilisée par les instructions lgdt/sgdt et lidt/sidt
    struct [[gnu::packed]] DescriptorPtr {
        std::uint16_t limit; // Taille de la table - 1
        std::uint64_t base;  // Adresse linéaire de la table
    };

    // ====================================================
    // GLOBAL DESCRIPTOR TABLE (GDT)
    // ====================================================

    struct [[gnu::packed]] GDTEntry {
        std::uint16_t limit_low;
        std::uint16_t base_low;
        std::uint8_t  base_mid;
        std::uint8_t  access;       // Masques GDT_ACCESS_*
        std::uint8_t  granularity;  // Masques GDT_FLAG_* + limit_high (4 bits)
        std::uint8_t  base_high;
    };

    // Masques pour l'octet d'accès (Access Byte) de la GDT
    constexpr std::uint8_t GDT_ACCESS_PRESENT     = 0x80; // Présent en mémoire
    constexpr std::uint8_t GDT_ACCESS_RING0       = 0x00; // Niveau de privilège Kernel
    constexpr std::uint8_t GDT_ACCESS_RING3       = 0x60; // Niveau de privilège User (bits 5 et 6)
    constexpr std::uint8_t GDT_ACCESS_SYSTEM      = 0x10; // 1 = Code/Données, 0 = TSS/LDT
    constexpr std::uint8_t GDT_ACCESS_EXECUTABLE  = 0x08; // 1 = Code, 0 = Données
    constexpr std::uint8_t GDT_ACCESS_RW          = 0x02; // Read (pour code), Write (pour données)
    constexpr std::uint8_t GDT_ACCESS_ACCESSED    = 0x01; // Mis à 1 par le CPU

    // Masques pour l'octet de granularité (Flags) de la GDT
    constexpr std::uint8_t GDT_FLAG_GRANULARITY_4K = 0x80; // Les limites sont en blocs de 4 Ko
    constexpr std::uint8_t GDT_FLAG_SIZE_32        = 0x40; // Mode protégé 32 bits
    constexpr std::uint8_t GDT_FLAG_LONG_MODE      = 0x20; // Mode 64 bits (doit être exclusif avec SIZE_32)

    // ====================================================
    // INTERRUPT DESCRIPTOR TABLE (IDT)
    // ====================================================

    // En 64-bit, une entrée IDT fait 16 octets (contre 8 en 32-bit)
    struct [[gnu::packed]] IDTEntry {
        std::uint16_t offset_low;   // Bits 0..15 de l'adresse de l'ISR
        std::uint16_t selector;     // Sélecteur du segment de code de la GDT
        std::uint8_t  ist;          // Interrupt Stack Table offset (0 = ne pas utiliser)
        std::uint8_t  type_attr;    // Masques IDT_ATTR_*
        std::uint16_t offset_mid;   // Bits 16..31 de l'adresse
        std::uint32_t offset_high;  // Bits 32..63 de l'adresse
        std::uint32_t zero;         // Réservé, doit être à 0
    };

    // Masques pour l'octet d'attributs de l'IDT
    constexpr std::uint8_t IDT_ATTR_PRESENT       = 0x80; // Porte présente
    constexpr std::uint8_t IDT_ATTR_RING0         = 0x00; // Appelable uniquement par le Kernel
    constexpr std::uint8_t IDT_ATTR_RING3         = 0x60; // Appelable par l'espace User (ex: syscalls int 0x80)
    constexpr std::uint8_t IDT_ATTR_INTERRUPT_32  = 0x0E; // Porte d'interruption (désactive les interruptions locales)
    constexpr std::uint8_t IDT_ATTR_TRAP_32       = 0x0F; // Porte de trap (ne modifie pas les interruptions)

    enum PrivilegeLevel {
        /**
         * Niveau de privilège 0 (niveau le plus élevé) : ce niveau est utilisé par les composants critiques du logiciel
         * système qui nécessitent un accès direct à toutes les ressources du processeur et du système, ainsi qu'un
         * contrôle sur celles-ci. Cela peut inclure le BIOS, les fonctions de gestion de la mémoire et les gestionnaires
         * d'interruptions.
         */
        Ring0 = 0,

        /**
         * Niveau de privilège 1 (privilège modéré) : ce niveau est utilisé par des services logiciels système moins critiques,
         * capables d'accéder à un ensemble limité de ressources du processeur et du système et de les contrôler. Les logiciels
         * s'exécutant à ces niveaux de privilège peuvent inclure certains pilotes de périphériques et routines de bibliothèque.
         * Les privilèges effectifs associés à ce niveau sont définis par le système d'exploitation.
         */
        Ring1 = 1,

        /**
         * Niveau de privilège 2 (privilège modéré) : tout comme le niveau 1, ce niveau est utilisé par des services logiciels
         * système moins critiques, capables d'accéder à un ensemble limité de ressources du processeur et du système et de les
         * contrôler. Les privilèges effectifs associés à ce niveau sont définis par le système d'exploitation.
         */
        Ring2 = 2,

        /**
         * Privilege-level 3 (least privilege): This level is used by application software. Software running at privilege-level 3
         * is normally prevented from directly accessing most processor and system resources. Instead, applications request access
         * to the protected processor and system resources by calling more-privileged service routines to perform the accesses.
         */
        Ring3 = 3,
    };

} // namespace x86_64