#pragma once

/**
 * @file pci_bus.hpp
 * @brief Le bus PCI, vu par le modèle de périphériques.
 *
 * ## Il déclare le pont hôte, pas les fonctions
 * Comme tout bus, il **trouve** et ne fait rien d'autre : ce qu'il trouve
 * ici, ce sont les fenêtres de configuration que le firmware a annoncées —
 * table MCFG sur x86_64, nœud `pci-host-ecam-generic` du Device Tree
 * ailleurs, ou les ports 0xCF8/0xCFC en dernier recours. Il en fait un
 * `Device` `aura,pci-host`, que le pilote de pont hôte prend en charge.
 *
 * C'est le **pilote** qui énumère ensuite et déclare chaque fonction : sonder
 * l'espace de configuration est une action sur le matériel, pas une lecture
 * de ce que le firmware décrit.
 */

#include "dev/bus.hpp"

namespace aura::kernel::dev {

    class PciBus final : public Bus {
    public:
        [[nodiscard]] const char*  Name() const override { return "pci"; }
        [[nodiscard]] DeviceStatus Scan(DriverManager& manager, Device& root) override;
    };

} // namespace aura::kernel::dev
