#pragma once

/**
 * @file pci_address.hpp
 * @brief Adressage et format de l'espace de configuration PCI.
 *
 * ## Quatre nombres pour désigner une fonction
 * ```text
 * segment : domaine PCI, un par pont hôte
 *   bus   : 0..255
 *  device : 0..31   (on dit aussi « slot »)
 * function: 0..7
 * ```
 *
 * Les trois derniers forment le **BDF**, que le matériel émet sur le bus et que
 * l'IOMMU lit pour savoir à quelles tables soumettre un accès. Le segment n'en
 * fait pas partie : il distingue deux ponts hôtes, et deux machines à un seul
 * pont ne le montrent jamais.
 *
 * ## Le piège de la fonction absente
 * Lire l'identifiant constructeur d'une fonction qui n'existe pas ne provoque
 * aucune erreur : le pont hôte répond `0xFFFF`, parce que personne ne tire les
 * lignes de données vers le bas. Un code qui ne teste pas cette valeur énumère
 * donc 32 × 8 périphériques fantômes par bus.
 */

#include <cstdint>

namespace aura::kernel::pci {

    // Réponse du bus quand personne ne répond. Ce n'est pas un identifiant.
    inline constexpr std::uint16_t INVALID_VENDOR = 0xFFFF;
    inline constexpr std::uint8_t  MAX_DEVICE     = 32;
    inline constexpr std::uint8_t  MAX_FUNCTION   = 8;

    // Octets d'espace de configuration par fonction, PCI puis PCI Express.
    inline constexpr std::uint16_t LEGACY_CONFIG_SIZE   = 256;
    inline constexpr std::uint16_t EXTENDED_CONFIG_SIZE = 4096;

    /**
     * @brief Désignation d'une fonction sur un bus.
     *
     * Le type existe pour la même raison que `PhysicalAddress` : un BDF, un
     * numéro de bus et un indice de BAR sont tous des entiers, et les confondre
     * ne se voit ni à la compilation ni au premier essai.
     */
    class PciAddress {
    public:
        constexpr PciAddress() = default;

        constexpr PciAddress(std::uint16_t segment,
                             std::uint8_t bus,
                             std::uint8_t device,
                             std::uint8_t function)
            : m_segment(segment),
              m_bus(bus),
              m_device(device & 0x1Fu),
              m_function(function & 0x07u) {}

        [[nodiscard]] constexpr std::uint16_t Segment() const { return m_segment; }
        [[nodiscard]] constexpr std::uint8_t  Bus() const { return m_bus; }
        [[nodiscard]] constexpr std::uint8_t  Device() const { return m_device; }
        [[nodiscard]] constexpr std::uint8_t  Function() const { return m_function; }

        // Périphérique et fonction réunis, tels que le matériel les encode.
        [[nodiscard]] constexpr std::uint8_t DeviceFunction() const {
            return static_cast<std::uint8_t>((m_device << 3) | m_function);
        }

        // BDF sur seize bits : c'est l'identifiant que l'IOMMU reçoit.
        [[nodiscard]] constexpr std::uint16_t Bdf() const {
            return static_cast<std::uint16_t>((m_bus << 8) | DeviceFunction());
        }

        [[nodiscard]] constexpr bool operator==(const PciAddress&) const = default;

    private:
        std::uint16_t m_segment  = 0;
        std::uint8_t  m_bus      = 0;
        std::uint8_t  m_device   = 0;
        std::uint8_t  m_function = 0;
    };

    // ========================================================================
    // Registres de l'en-tête, communs aux deux types
    // ========================================================================
    namespace Register {
        inline constexpr std::uint16_t VENDOR_ID      = 0x00;
        inline constexpr std::uint16_t DEVICE_ID      = 0x02;
        inline constexpr std::uint16_t COMMAND        = 0x04;
        inline constexpr std::uint16_t STATUS         = 0x06;
        inline constexpr std::uint16_t REVISION       = 0x08;
        inline constexpr std::uint16_t PROG_INTERFACE = 0x09;
        inline constexpr std::uint16_t SUBCLASS       = 0x0A;
        inline constexpr std::uint16_t CLASS_CODE     = 0x0B;
        inline constexpr std::uint16_t CACHE_LINE     = 0x0C;
        inline constexpr std::uint16_t HEADER_TYPE    = 0x0E;
        inline constexpr std::uint16_t BIST           = 0x0F;

        // Six registres d'adresse de base, de quatre octets chacun.
        inline constexpr std::uint16_t BAR0 = 0x10;

        // --- Type 0 : périphérique terminal ---
        inline constexpr std::uint16_t SUBSYSTEM_VENDOR = 0x2C;
        inline constexpr std::uint16_t SUBSYSTEM_ID     = 0x2E;
        inline constexpr std::uint16_t EXPANSION_ROM    = 0x30;
        inline constexpr std::uint16_t CAPABILITIES     = 0x34;
        inline constexpr std::uint16_t INTERRUPT_LINE   = 0x3C;
        inline constexpr std::uint16_t INTERRUPT_PIN    = 0x3D;

        // --- Type 1 : pont ---
        inline constexpr std::uint16_t PRIMARY_BUS     = 0x18;
        inline constexpr std::uint16_t SECONDARY_BUS   = 0x19;
        inline constexpr std::uint16_t SUBORDINATE_BUS = 0x1A;
    }
 // namespace Register

    // Bits du registre de commande.
    namespace Command {
        inline constexpr std::uint16_t IO_SPACE     = 1u << 0;
        inline constexpr std::uint16_t MEMORY_SPACE = 1u << 1;
        inline constexpr std::uint16_t BUS_MASTER   = 1u << 2;

        // Les deux bits qui font répondre le périphérique à des adresses. Ils
        // doivent être coupés pendant le dimensionnement d'un BAR : sinon le
        // périphérique décode, le temps de deux écritures, à une adresse
        // absurde — et recouvre ce qui s'y trouve.
        inline constexpr std::uint16_t DECODE = IO_SPACE | MEMORY_SPACE;
    }
 // namespace Command

    // Champ `header_type`, bits 6:0 ; le bit 7 dit « multifonction ».
    namespace HeaderType {
        inline constexpr std::uint8_t MASK         = 0x7F;
        inline constexpr std::uint8_t MULTIFUNCTION = 0x80;

        inline constexpr std::uint8_t ENDPOINT = 0x00;
        inline constexpr std::uint8_t BRIDGE   = 0x01;
        inline constexpr std::uint8_t CARDBUS  = 0x02;
    }
 // namespace HeaderType

    // Classes de périphériques, réduites à celles que le noyau nomme.
    namespace Class {
        inline constexpr std::uint8_t UNCLASSIFIED  = 0x00;
        inline constexpr std::uint8_t MASS_STORAGE  = 0x01;
        inline constexpr std::uint8_t NETWORK       = 0x02;
        inline constexpr std::uint8_t DISPLAY       = 0x03;
        inline constexpr std::uint8_t MULTIMEDIA    = 0x04;
        inline constexpr std::uint8_t MEMORY        = 0x05;
        inline constexpr std::uint8_t BRIDGE        = 0x06;
        inline constexpr std::uint8_t COMMUNICATION = 0x07;
        inline constexpr std::uint8_t SYSTEM        = 0x08;
        inline constexpr std::uint8_t INPUT         = 0x09;
        inline constexpr std::uint8_t SERIAL_BUS    = 0x0C;
        inline constexpr std::uint8_t WIRELESS      = 0x0D;
    }
 // namespace Class

    // Nom lisible d'une classe, pour la découverte matérielle.
    [[nodiscard]] const char* ClassName(std::uint8_t class_code, std::uint8_t subclass);

    // Nom d'un constructeur connu, ou `nullptr`. Volontairement très court :
    // une base complète pèse des centaines de kilooctets pour un confort de
    // diagnostic, ce qui n'a pas sa place dans une image de noyau.
    [[nodiscard]] const char* VendorName(std::uint16_t vendor);

}
 // namespace aura::kernel::pci