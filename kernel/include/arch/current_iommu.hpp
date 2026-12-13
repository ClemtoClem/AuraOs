#pragma once

/**
 * @file current_iommu.hpp
 * @brief Sélection des backends d'IOMMU de l'architecture courante.
 *
 * Sixième point de sélection d'architecture du noyau, après `current.hpp`,
 * `current_paging.hpp`, `current_cache.hpp`, `current_smp.hpp` et
 * `current_crc32.hpp`.
 *
 * Il diffère de tous les précédents sur un point, et ce point est la raison
 * d'être de ce fichier : les autres désignent **un** backend, celui-ci en
 * publie une **liste ordonnée**. Une image x86_64 démarre indifféremment sur
 * une machine Intel et sur une machine AMD ; le `#if` ci-dessous choisit les
 * candidats possibles, et seule la lecture des tables du firmware, à
 * l'amorçage, tranche entre eux.
 *
 * L'ordre de la liste est l'ordre d'essai. Le premier dont `Probe` répond
 * `true` l'emporte, et `NoIommu` sert de repli sans figurer ici.
 */

#include <cstddef>

#include "memory/dma/iommu.hpp"

namespace arch {

    /**
     * @brief Backends à essayer, dans l'ordre.
     *
     * @param count Nombre d'entrées du tableau rendu.
     * @returns Un tableau de tables d'opérations, toutes en mémoire morte, ou
     *          `nullptr` si l'architecture n'en propose aucun.
     */
    [[nodiscard]] const aura::kernel::memory::IommuOps* const* IommuBackends(std::size_t& count);

}
 // namespace arch