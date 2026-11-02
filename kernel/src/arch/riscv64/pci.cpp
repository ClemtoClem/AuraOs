/**
 * @file pci.cpp
 * @brief Absence de ports d'entrée-sortie sur cette architecture.
 *
 * Ni ARM ni RISC-V n'ont d'espace d'adressage d'E/S séparé : tout passe par la
 * mémoire. L'espace de configuration PCI n'y est donc atteignable que par
 * ECAM, dont le Device Tree donne l'adresse. Une machine dont l'arbre ne
 * déclarerait aucun pont hôte n'aurait tout simplement pas de bus PCI.
 */
#include "hal/pci.hpp"

namespace HAL::Pci {

bool HasPortAccess(void) {
    return false;
}

} /* namespace HAL::Pci */
