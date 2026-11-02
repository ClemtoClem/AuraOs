#pragma once

/**
 * @brief Structures de la spécification Multiboot2, telles que GRUB2 les dépose
 *        en mémoire avant de sauter dans le noyau.
 *
 * La structure d'information est une suite de « tags » alignés sur 8 octets,
 * chacun préfixé de son type et de sa taille, et terminée par un tag de type 0.
 */

#include <cstdint>

namespace x86_64::Multiboot2 {

    /// Valeur présente dans EAX au démarrage, preuve que le chargeur est conforme.
    constexpr std::uint32_t BOOT_MAGIC = 0x36D76289;

    /// Types de tags exploités par la HAL.
    enum TagType : std::uint32_t {
        TAG_END              = 0,
        TAG_COMMAND_LINE     = 1,
        TAG_BOOTLOADER_NAME  = 2,
        TAG_MODULE           = 3,
        TAG_BASIC_MEMINFO    = 4,
        TAG_BOOT_DEVICE      = 5,
        TAG_MEMORY_MAP       = 6,
        TAG_FRAMEBUFFER      = 8,
        TAG_ACPI_OLD_RSDP    = 14,
        TAG_ACPI_NEW_RSDP    = 15,
    };

    /// Types de plages de la carte mémoire (tag 6).
    enum MemoryMapEntryType : std::uint32_t {
        MEMORY_AVAILABLE        = 1,
        MEMORY_RESERVED         = 2,
        MEMORY_ACPI_RECLAIMABLE = 3,
        MEMORY_NVS              = 4,
        MEMORY_BADRAM           = 5,
    };

    /// En-tête global de la structure d'information (pointée par EBX).
    struct [[gnu::packed]] InfoHeader {
        std::uint32_t total_size;
        std::uint32_t reserved;
    };

    /// En-tête commun à tous les tags.
    struct [[gnu::packed]] Tag {
        std::uint32_t type;
        std::uint32_t size;
    };

    /// Tags 1 et 2 : chaîne terminée par '\0' à la suite de l'en-tête.
    struct [[gnu::packed]] StringTag {
        Tag  header;
        char string[1];
    };

    /**
     * @brief Tags 14 et 15 : copie du RSDP ACPI, à la suite de l'en-tête.
     *
     * Le chargeur recopie le pointeur racine plutôt que d'en donner l'adresse :
     * la copie survit donc même si le firmware réutilise la mémoire d'origine.
     * Les tables qu'elle désigne, elles, restent à leur adresse physique.
     */
    struct [[gnu::packed]] AcpiTag {
        Tag          header;
        std::uint8_t rsdp[1];
    };

    /// Une entrée de la carte mémoire.
    struct [[gnu::packed]] MemoryMapEntry {
        std::uint64_t base_address;
        std::uint64_t length;
        std::uint32_t type;
        std::uint32_t reserved;
    };

    /// Tag 6 : carte mémoire complète.
    struct [[gnu::packed]] MemoryMapTag {
        Tag           header;
        std::uint32_t entry_size;     ///< Peut croître dans de futures révisions.
        std::uint32_t entry_version;
        MemoryMapEntry entries[1];
    };

    /// Tag 8 : framebuffer linéaire.
    struct [[gnu::packed]] FramebufferTag {
        Tag           header;
        std::uint64_t address;
        std::uint32_t pitch;
        std::uint32_t width;
        std::uint32_t height;
        std::uint8_t  bpp;
        std::uint8_t  type;           ///< 0 = indexé, 1 = RGB, 2 = texte VGA.
        std::uint16_t reserved;
    };

} // namespace x86_64::Multiboot2
