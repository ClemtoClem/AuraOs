#pragma once

/**
 * @brief Backend d'isolation AMD-Vi.
 *
 * ## Ce qui le distingue de VT-d
 *
 * ```text
 * BDF du périphérique
 *        |
 *        v
 *  Device Table        (65536 entrées de 32 octets, indexée par le BDF entier)
 *        |
 *        v
 *  Tables hôtes        (jusqu'à six niveaux)
 *        |
 *        v
 *  Mémoire physique
 * ```
 *
 * Trois différences comptent, et aucune n'est cosmétique :
 *
 *   - **une seule table**, indexée par le BDF complet, là où Intel en enchaîne
 *     deux. Elle fait donc deux mébioctets, alloués d'un bloc ;
 *   - **un anneau de commandes**. Une invalidation chez Intel est une écriture
 *     de registre suivie d'une attente ; chez AMD, c'est une commande publiée
 *     dans un anneau, suivie d'une commande d'attente dont l'achèvement se lit
 *     **en mémoire**, pas dans un registre ;
 *   - **le numéro de niveau est inscrit dans chaque entrée**. Une entrée qui le
 *     porterait faux ferait descendre le matériel dans la mauvaise table.
 */
#include <cstddef>
#include <cstdint>

#include "memory/dma/iommu.hpp"

namespace x86_64::AmdVi {

    /// Table d'opérations du backend, en mémoire morte.
    extern const aura::kernel::memory::IommuOps OPS;
    /// Nombre d'unités réellement mises en service.
    [[nodiscard]] std::size_t UnitCount(void);
    /// Adresse physique des registres de la n-ième unité, ou 0.
    [[nodiscard]] std::uint64_t UnitAddress(std::size_t index);
    /// Niveaux de traduction retenus, ou 0 si aucune unité.
    [[nodiscard]] unsigned Levels(void);
    /// Largeur d'adresse offerte aux périphériques, en bits.
    [[nodiscard]] unsigned AddressWidth(void);
    /**
     * @brief Relève les événements consignés par le matériel.
     *
     * L'équivalent AMD des enregistrements de faute d'Intel, à ceci près qu'ils
     * arrivent dans un **anneau en mémoire** et non dans des registres.
     *
     * @returns Le nombre d'événements relevés et consommés.
     */
    std::size_t PollEvents(void);
} /* namespace x86_64::AmdVi */
