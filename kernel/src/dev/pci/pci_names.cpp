/**
 * @file pci_names.cpp
 * @brief Noms lisibles des classes et de quelques constructeurs.
 *
 * Volontairement court. La base complète des identifiants PCI pèse plusieurs
 * centaines de kilooctets ; l'embarquer dans une image de noyau pour le seul
 * confort du diagnostic serait disproportionné. Ne figurent ici que les classes
 * normalisées — qui tiennent en une page et ne changent pas — et les quelques
 * constructeurs qu'on rencontre sur une machine émulée.
 */
#include "dev/pci/pci_address.hpp"

namespace aura::kernel::pci {

const char* ClassName(std::uint8_t class_code, std::uint8_t subclass) {
    switch (class_code) {
        case Class::UNCLASSIFIED:
            return "Périphérique non classé";

        case Class::MASS_STORAGE:
            switch (subclass) {
                case 0x01: return "Contrôleur IDE";
                case 0x06: return "Contrôleur SATA";
                case 0x08: return "Contrôleur NVMe";
                default:   return "Contrôleur de stockage";
            }

        case Class::NETWORK:
            return (subclass == 0x00) ? "Contrôleur Ethernet" : "Contrôleur réseau";

        case Class::DISPLAY:
            return (subclass == 0x00) ? "Contrôleur VGA" : "Contrôleur d'affichage";

        case Class::MULTIMEDIA:
            return "Contrôleur multimédia";

        case Class::MEMORY:
            return "Contrôleur de mémoire";

        case Class::BRIDGE:
            switch (subclass) {
                case 0x00: return "Pont hôte";
                case 0x01: return "Pont ISA";
                case 0x04: return "Pont PCI-PCI";
                case 0x09: return "Pont PCI-PCI (soustractif)";
                default:   return "Pont";
            }

        case Class::COMMUNICATION:
            return "Contrôleur de communication";

        case Class::SYSTEM:
            switch (subclass) {
                case 0x00: return "Contrôleur d'interruptions";
                case 0x02: return "Contrôleur DMA";
                case 0x03: return "Minuterie système";
                default:   return "Périphérique système";
            }

        case Class::INPUT:
            return "Périphérique d'entrée";

        case Class::SERIAL_BUS:
            switch (subclass) {
                case 0x03: return "Contrôleur USB";
                case 0x05: return "Contrôleur SMBus";
                default:   return "Contrôleur de bus série";
            }

        case Class::WIRELESS:
            return "Contrôleur sans fil";

        default:
            return "Périphérique";
    }
}

const char* VendorName(std::uint16_t vendor) {
    switch (vendor) {
        case 0x1022: return "AMD";
        case 0x106B: return "Apple";
        case 0x10DE: return "NVIDIA";
        case 0x10EC: return "Realtek";
        case 0x1234: return "QEMU";
            // Carte graphique virtuelle « bochs »
        case 0x1AF4: return "Red Hat (virtio)";
        case 0x1B36: return "Red Hat (QEMU)";
        case 0x8086: return "Intel";
        default:     return nullptr;
    }
}

} /* namespace aura::kernel::pci */