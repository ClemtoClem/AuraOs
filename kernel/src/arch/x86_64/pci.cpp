/**
 * @file pci.cpp
 * @brief Ce que le x86_64 a de particulier sur le bus PCI : les ports.
 *
 * Le mécanisme dit « configuration type 1 » — une adresse écrite en 0xCF8, une
 * donnée lue ou écrite en 0xCFC — existe depuis le PCI d'origine et ne dépend
 * d'aucune table. Il fonctionne donc là où le firmware ne déclare rien, ce qui
 * est le cas de la machine QEMU par défaut : son pont hôte i440FX n'a pas de
 * MCFG, et sans ce recours aucun périphérique ne serait visible.
 */
#include "hal/pci.hpp"

namespace HAL::Pci {

bool HasPortAccess(void) {
    return true;
}

} /* namespace HAL::Pci */