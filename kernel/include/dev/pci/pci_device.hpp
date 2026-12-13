#pragma once

/**
 * @file pci_device.hpp
 * @brief Une fonction PCI découverte, et ses registres d'adresse de base.
 */

#include <cstdint>

#include "dev/pci/pci_address.hpp"
#include "memory/core/address.hpp"
#include "memory/dma/iommu_types.hpp"

namespace aura::kernel::pci {

    // Ce qu'un BAR décode.
    enum class BarKind : std::uint8_t {
        None,       ///< BAR non implémenté.
        Memory32,   ///< Fenêtre mémoire adressable sur 32 bits.
        Memory64,   ///< Fenêtre mémoire sur 64 bits ; consomme deux BAR.
        PortIo,     ///< Fenêtre de ports d'entrée-sortie.
    };

    [[nodiscard]] const char* Describe(BarKind kind);

    /**
     * @brief Un registre d'adresse de base, une fois décodé et dimensionné.
     *
     * La taille ne se lit nulle part : elle se **déduit**. On écrit des uns
     * partout dans le registre, et le périphérique remet à zéro les bits qu'il
     * ne décode pas ; le premier bit resté à un donne la taille de la fenêtre.
     * L'opération est destructive le temps de deux écritures, ce qui impose de
     * couper le décodage pendant qu'elle a lieu — voir `Command::DECODE`.
     */
    struct PciBar {
        BarKind       kind = BarKind::None;
        std::uint64_t base = 0;     ///< Adresse programmée par le firmware
        std::uint64_t size = 0;     ///< Longueur décodée, toujours une puissance de deux
        bool          prefetchable = false;

        [[nodiscard]] bool IsValid() const { return kind != BarKind::None && size != 0; }

        [[nodiscard]] bool IsMemory() const {
            return kind == BarKind::Memory32 || kind == BarKind::Memory64;
        }

        // Adresse physique de la fenêtre, si c'est de la mémoire.
        [[nodiscard]] memory::PhysicalAddress Physical() const {
            return memory::PhysicalAddress{base};
        }
    };

    // Registres d'adresse de base d'un en-tête de type 0.
    inline constexpr std::size_t MAX_BARS = 6;

    /**
     * @brief Une fonction PCI, telle que l'énumération l'a trouvée.
     *
     * Objet plat, sans propriété ni allocation : il décrit ce qui a été lu, et
     * le bus le garde dans un tableau statique. Un pilote s'y référera par
     * adresse, jamais en le copiant.
     */
    struct PciDevice {
        PciAddress address{};

        std::uint16_t vendor           = INVALID_VENDOR;
        std::uint16_t device           = 0;
        std::uint16_t subsystem_vendor = 0;
        std::uint16_t subsystem        = 0;

        std::uint8_t class_code     = 0;
        std::uint8_t subclass       = 0;
        std::uint8_t prog_interface = 0;
        std::uint8_t revision       = 0;

        std::uint8_t header_type   = 0;     ///< Bits 6:0, le bit multifonction ôté
        bool         multifunction = false;

        // Numéros de bus couverts, pour un pont. Nuls sur un terminal.
        std::uint8_t secondary_bus   = 0;
        std::uint8_t subordinate_bus = 0;

        std::uint8_t interrupt_pin  = 0;
        std::uint8_t interrupt_line = 0;

        PciBar bars[MAX_BARS]{};

        /**
         * @brief Unité de remappage qui couvre ce périphérique.
         * Renseignée par l'IOMMU au moment où elle lit les portées déclarées par
         * le firmware. `HAS_NO_UNIT` tant qu'aucune ne l'a réclamé — ce qui, sur
         * une machine sans IOMMU, reste vrai pour tout le monde.
         */
        static constexpr std::uint8_t HAS_NO_UNIT = 0xFF;
        std::uint8_t                  iommu_unit  = HAS_NO_UNIT;

        [[nodiscard]] bool IsValid() const { return vendor != INVALID_VENDOR; }

        [[nodiscard]] bool IsBridge() const {
            return header_type == HeaderType::BRIDGE;
        }

        // Identité telle que l'IOMMU la reçoit sur le bus.
        [[nodiscard]] memory::DeviceStream Stream() const {
            return memory::DeviceStream::FromPci(address.Segment(), address.Bus(),
                                                 address.Device(), address.Function());
        }
    };

}
 // namespace aura::kernel::pci