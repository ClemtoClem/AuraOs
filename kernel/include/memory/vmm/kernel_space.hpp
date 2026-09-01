#pragma once

/**
 * @brief Espace d'adressage du noyau.
 *
 * ## Ce qu'il remplace
 *
 * Jusqu'ici, chaque architecture batissait ses tables dans son propre
 * `mmu.cpp`, avec sa reserve statique de trames et sa logique de mappage
 * dupliquee trois fois. Ce module fait le meme travail une seule fois, au-dessus
 * du backend et du gestionnaire de memoire physique.
 *
 * ## Ce qu'il mappe
 *
 * L'identite, en deux morceaux :
 *
 *   [0, DEVICE_LIMIT)   peripheriques projetes, memoire de type Device
 *   regions utilisables  RAM, memoire normale
 *
 * L'identite parce que le noyau s'execute a son adresse physique : toute autre
 * correspondance ferait disparaitre le code en cours d'execution a la seconde ou
 * les nouvelles tables deviennent actives.
 *
 * Le decoupage n'est pas cosmetique. Ecrire dans un registre de peripherique a
 * travers un cache write-back signifie que l'ecriture pourra n'atteindre le
 * materiel que bien plus tard, ou jamais.
 *
 * ## Verification avant bascule
 *
 * Activer des tables incompletes ne produit pas un message d'erreur : le
 * processeur faute sur l'instruction suivante, faute a nouveau en tentant de la
 * traiter, et la machine redemarre en boucle sans rien afficher. Les nouvelles
 * tables sont donc eprouvees sur les adresses critiques — le code courant, la
 * pile, la console — *avant* d'etre activees.
 */

#include <cstdint>

#include "arch/current_paging.hpp"
#include "hal/boot_info.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/address_space.hpp"

namespace kernel::memory {

    using KernelAddressSpace = AddressSpace<arch::Paging>;

    /**
     * @brief Batit les tables du noyau et les active.
     *
     * @param info   Carte memoire, source des regions a mapper.
     * @param frames Gestionnaire physique, source des tables.
     *
     * @post Les nouvelles tables sont actives et l'ancienne configuration —
     *       celle du code d'amorçage — n'est plus referencee.
     */
    MemoryStatus InitialiseKernelSpace(const HAL::BootInfo& info,
                                       PhysicalMemoryManager& frames);

    /// Espace d'adressage du noyau. Valide apres InitialiseKernelSpace.
    [[nodiscard]] KernelAddressSpace& KernelSpace();

    /**
     * @brief Installe le gestionnaire de fautes de page.
     *
     * Il commence par soumettre la faute a l'espace d'adressage du noyau :
     * allocation paresseuse, duplication d'une page partagee ou retour d'une
     * page evincee s'y resolvent sans que personne ne le remarque. Ce n'est
     * qu'apres son refus que la faute devient fatale — et le diagnostic nomme
     * alors l'adresse, la nature de l'acces, la cause et la zone concernee.
     */
    bool InstallPageFaultHandler();

    /// Nombre de fautes resolues silencieusement depuis le demarrage.
    [[nodiscard]] std::uint64_t ResolvedFaultCount();

} /* namespace kernel::memory */
