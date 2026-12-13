#pragma once

/**
 * @brief Espace d'adressage du noyau.
 *
 * ## Ce qu'il remplace
 * Jusqu'ici, chaque architecture bâtissait ses tables dans son propre
 * `mmu.cpp`, avec sa réserve statique de trames et sa logique de mappage
 * dupliquée trois fois. Ce module fait le même travail une seule fois, au-dessus
 * du backend et du gestionnaire de mémoire physique.
 *
 * ## Ce qu'il mappe
 * L'identité, en deux morceaux :
 *   [0, DEVICE_LIMIT)    périphériques projetés, mémoire de type Device
 *   Régions utilisables   RAM, mémoire normale
 *
 * L'identité parce que le noyau s'exécute à son adresse physique : toute autre
 * correspondance ferait disparaître le code en cours d'exécution à la seconde où
 * les nouvelles tables deviennent actives.
 *
 * Le découpage n'est pas cosmétique. Écrire dans un registre de périphérique à
 * travers un cache write-back signifie que l'écriture pourra n'atteindre le
 * matériel que bien plus tard, ou jamais.
 *
 * ## Vérification avant bascule
 * Activer des tables incomplètes ne produit pas un message d'erreur : le
 * processeur faute sur l'instruction suivante, faute à nouveau en tentant de la
 * traiter, et la machine redémarre en boucle sans rien afficher. Les nouvelles
 * tables sont donc éprouvées sur les adresses critiques — le code courant, la
 * pile, la console — *avant* d'être activées.
 */

#include <cstdint>

#include "arch/current_paging.hpp"
#include "hal/boot_info.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/address_space.hpp"

namespace aura::kernel::memory {

    using KernelAddressSpace = AddressSpace<arch::Paging>;

    /**
     * @brief Bâtit les tables du noyau et les active.
     *
     * @param info   Carte mémoire, source des régions à mapper.
     * @param frames Gestionnaire physique, source des tables.
     *
     * @post Les nouvelles tables sont actives et l'ancienne configuration —
     *       celle du code d'amorçage — n'est plus référencée.
     */
    MemoryStatus InitialiseKernelSpace(const HAL::BootInfo& info,
                                       PhysicalMemoryManager& frames);

    // Espace d'adressage du noyau. Valide après InitialiseKernelSpace.
    [[nodiscard]] KernelAddressSpace& KernelSpace();

    /**
     * @brief Installe le gestionnaire de fautes de page.
     *
     * Il commence par soumettre la faute à l'espace d'adressage du noyau :
     * allocation paresseuse, duplication d'une page partagée ou retour d'une
     * page évincée s'y résolvent sans que personne ne le remarque. Ce n'est
     * qu me après son refus que la faute devient fatale — et le diagnostic nomme
     * alors l'adresse, la nature de l'accès, la cause et la zone concernée.
     */
    bool InstallPageFaultHandler();

    // Nombre de fautes résolues silencieusement depuis le démarrage.
    [[nodiscard]] std::uint64_t ResolvedFaultCount();

} /* namespace aura::kernel::memory */