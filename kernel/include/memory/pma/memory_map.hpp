#pragma once

/**
 * @brief Balayage de la carte memoire en evitant les regions reservees.
 *
 * L'allocateur d'amorçage et le gestionnaire physique ont le meme besoin :
 * parcourir une region utilisable en sautant tout ce qui ne doit pas etre
 * distribue — image du noyau, firmware, tables ACPI, memoire defectueuse, et
 * pour le second la reserve deja consommee par le premier.
 *
 * Le balayage est subtil — bornes semi-ouvertes, obstacles qui se chevauchent,
 * fragments vides — et le dupliquer garantirait qu'une correction n'atteigne
 * qu'une des deux copies. Il est donc ecrit une seule fois ici.
 */

#include <cstddef>
#include <cstdint>

#include "hal/boot_info.hpp"
#include "memory/core/address.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"

namespace kernel::memory {

    /**
     * @brief Ensemble borne de plages a eviter.
     *
     * Volontairement de taille fixe : il est construit pendant l'amorçage, avant
     * tout allocateur, et ne peut donc rien allouer lui-meme.
     */
    class ObstacleSet {
    public:
        /// Une entree par region de la carte, plus la reserve d'amorçage.
        static constexpr std::size_t CAPACITY = HAL::MAX_MEMORY_REGIONS + 4;

        constexpr ObstacleSet() = default;

        /**
         * @brief Ajoute une plage a eviter.
         *
         * La plage est alignee vers l'exterieur : une region reservee qui
         * n'occupe qu'une partie d'une trame condamne la trame entiere.
         *
         * @returns `false` si la capacite est atteinte — auquel cas mieux vaut
         *          echouer bruyamment que distribuer de la memoire interdite.
         */
        bool Add(PhysicalRange range) {
            if (range.IsEmpty()) {
                return true;
            }
            if (m_count >= CAPACITY) {
                return false;
            }
            m_items[m_count++] = range.AlignedOutward(Page::SIZE);
            return true;
        }

        [[nodiscard]] std::size_t Count() const { return m_count; }

        /**
         * @brief Appelle `visitor` sur chaque fragment de `candidate` qu'aucune
         *        plage evitee ne recouvre.
         *
         * Les fragments sont visites de gauche a droite et sont deja alignes
         * vers l'interieur : seules des trames entieres sont proposees.
         */
        template <typename Visitor>
        void ForEachGap(PhysicalRange candidate, Visitor&& visitor) const {
            PhysicalAddress cursor = candidate.Start();

            while (cursor < candidate.End()) {
                // Obstacle le plus proche a droite du curseur.
                PhysicalAddress obstacle_start = candidate.End();
                PhysicalAddress obstacle_end   = candidate.End();
                bool            blocked        = false;

                for (std::size_t index = 0; index < m_count; ++index) {
                    const PhysicalRange& obstacle = m_items[index];
                    if (obstacle.IsEmpty() || obstacle.End() <= cursor ||
                        obstacle.Start() >= candidate.End()) {
                        continue;
                    }

                    const PhysicalAddress start =
                        (obstacle.Start() > cursor) ? obstacle.Start() : cursor;
                    if (start < obstacle_start) {
                        obstacle_start = start;
                        obstacle_end   = obstacle.End();
                        blocked        = true;
                    }
                }

                if (cursor < obstacle_start) {
                    const PhysicalRange gap =
                        PhysicalRange::FromBounds(cursor, obstacle_start)
                            .AlignedInward(Page::SIZE);
                    if (!gap.IsEmpty()) {
                        visitor(gap);
                    }
                }

                if (!blocked) {
                    break;
                }

                // La progression est garantie : obstacle_end depasse strictement
                // le curseur, sinon l'obstacle aurait ete ecarte plus haut.
                cursor = (obstacle_end > cursor) ? obstacle_end : candidate.End();
            }
        }

        /**
         * @brief Construit l'ensemble a partir de toutes les regions non
         *        distribuables de la carte memoire.
         *
         * Seul le type `Usable` est distribuable. Les zones ACPI recuperables le
         * deviendront un jour, mais pas avant que leurs tables n'aient ete lues.
         */
        [[nodiscard]] static ObstacleSet FromBootInfo(const HAL::BootInfo& info) {
            ObstacleSet set;
            for (std::size_t index = 0; index < info.region_count; ++index) {
                const HAL::MemoryRegion& region = info.regions[index];
                if (region.type == HAL::MemoryType::Usable) {
                    continue;
                }
                set.Add(PhysicalRange::FromLength(PhysicalAddress{region.base},
                                                  region.length));
            }
            return set;
        }

    private:
        PhysicalRange m_items[CAPACITY]{};
        std::size_t   m_count = 0;
    };

    /**
     * @brief Appelle `visitor` sur chaque region utilisable de la carte memoire.
     */
    template <typename Visitor>
    void ForEachUsableRegion(const HAL::BootInfo& info, Visitor&& visitor) {
        for (std::size_t index = 0; index < info.region_count; ++index) {
            const HAL::MemoryRegion& region = info.regions[index];
            if (region.type != HAL::MemoryType::Usable || region.length == 0) {
                continue;
            }
            visitor(PhysicalRange::FromLength(PhysicalAddress{region.base},
                                              region.length));
        }
    }

} /* namespace kernel::memory */
