#pragma once

/**
 * @brief Balayage de la carte mémoire en évitant les régions réservées.
 *
 * L'allocateur d'amorçage et le gestionnaire physique ont le même besoin :
 * parcourir une région utilisable en sautant tout ce qui ne doit pas être
 * distribué — image du noyau, firmware, tables ACPI, mémoire défectueuse, et
 * pour le second la réserve déjà consommée par le premier.
 *
 * Le balayage est subtil — bornes semi-ouvertes, obstacles qui se chevauchent,
 * fragments vides — et le dupliquer garantirait qu'une correction n'atteigne
 * qu'une des deux copies. Il est donc écrit une seule fois ici.
 */
#include <cstddef>
#include <cstdint>

#include "hal/boot_info.hpp"
#include "memory/core/address.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Ensemble borné de plages à éviter.
     *
     * Volontairement de taille fixe : il est construit pendant l'amorçage, avant
     * tout allocateur, et ne peut donc rien allouer lui-même.
     */
    class ObstacleSet {
    public:
        // Une entrée par région de la carte, plus la réserve d'amorçage.
        static constexpr std::size_t CAPACITY = HAL::MAX_MEMORY_REGIONS + 4;
        constexpr ObstacleSet() = default;

        /**
         * @brief Ajoute une plage à éviter.
         *
         * La plage est alignée vers l'extérieur : une région réservée qui
         * n'occupe qu'une partie d'une trame condamne la trame entière.
         *
         * @returns `false` si la capacité est atteinte — auquel cas mieux vaut
         *          échouer bruyamment que distribuer de la mémoire interdite.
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
         *        plage évitée ne recouvre.
         *
         * Les fragments sont visités de gauche à droite et sont déjà alignés
         * vers l'intérieur : seules des trames entières sont proposées.
         */
        template <typename Visitor>
        void ForEachGap(PhysicalRange candidate, Visitor&& visitor) const {
            PhysicalAddress cursor = candidate.Start();

            while (cursor < candidate.End()) {
                // Obstacle le plus proche à droite du curseur.
                PhysicalAddress obstacle_start = candidate.End();
                PhysicalAddress obstacle_end   = candidate.End();
                bool
            blocked        = false;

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

                // La progression est garantie : obstacle_end dépasse strictement
                // le curseur, sinon l'obstacle aurait été écarté plus haut.
                cursor = (obstacle_end > cursor) ? obstacle_end : candidate.End();
            }
        }

        /**
         * @brief Construit l'ensemble à partir de toutes les régions non
         *        distribuables de la carte mémoire.
         *
         * Seul le type `Usable` est distribuable. Les zones ACPI récupérables le
         * deviendront un jour, mais pas avant que leurs tables n'aient été lues.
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
     * @brief Appelle `visitor` sur chaque région utilisable de la carte mémoire.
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

}
 // namespace aura::kernel::memory