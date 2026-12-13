#pragma once

/**
 * @file init.hpp
 * @brief Mise en service du modèle de périphériques.
 *
 * Dans cet ordre :
 * 1. le devfs, monté sur `/dev` — les pilotes y publient dès leur liaison ;
 * 2. les pilotes intégrés au noyau ;
 * 3. les bus, dont chaque déclaration est aussitôt proposée aux pilotes.
 *
 * Les pilotes avant les bus n'est pas une nécessité — le gestionnaire lie
 * dans les deux ordres — mais cela évite de proposer chaque périphérique
 * deux fois.
 */

#include <cstddef>

#include "dev/error.hpp"

namespace aura::kernel::dev {

    /// Ce que la mise en service a trouvé, pour le journal d'amorçage.
    struct DeviceSummary {
        std::size_t buses    = 0;
        std::size_t drivers  = 0;
        std::size_t devices  = 0;
        std::size_t bound    = 0;
        std::size_t deferred = 0;
        std::size_t rejected = 0;
        /// Nœuds du Device Tree hors de portée du bus de plateforme.
        std::size_t platform_skipped = 0;
    };

    /**
     * @brief Monte `/dev`, enregistre les pilotes intégrés et parcourt les bus.
     *
     * @pre Le tas, le gestionnaire physique, le VFS et l'espace d'adressage
     *      du noyau sont en service — le pilote de pont hôte PCI y projette
     *      ses fenêtres ECAM.
     *
     * @returns La première erreur rencontrée. Un bus absent de la machine
     *          n'en est pas une.
     */
    [[nodiscard]] DeviceStatus InitialiseDevices();

    [[nodiscard]] DeviceSummary Summarise();

} // namespace aura::kernel::dev
