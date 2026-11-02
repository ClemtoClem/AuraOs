#pragma once

/**
 * @file per_cpu.hpp
 * @brief Variables dupliquées par cœur.
 *
 * ## Pourquoi ce gabarit
 *
 * Une variable partagée par tous les cœurs impose un verrou, ou au moins une
 * opération atomique[cite: 59]. Une variable *par cœur* n'impose rien : chacun n'écrit que
 * la sienne, et la lecture d'un compteur local coûte exactement ce que coûte une
 * lecture ordinaire[cite: 59].
 *
 * C'est le socle de tout ce qui suit — file d'ordonnancement, compteur de
 * préemption, statistiques : autant de choses qu'il serait absurde de partager[cite: 59].
 *
 * ## Le faux partage
 *
 * Deux variables de cœurs différents tombant dans la même ligne de cache
 * s'invalident mutuellement à chaque écriture, alors qu'elles n'ont rien en
 * commun[cite: 59]. Le coût est invisible à la lecture du code et bien réel à l'exécution[cite: 59].
 * Chaque case est donc alignée sur une ligne de cache[cite: 59].
 */

#include <cstddef>

#include "cpu/cpu_id.hpp"
#include "cpu/cpu_local.hpp"
#include "cpu/topology.hpp"
#include "lib/contract.hpp"

namespace kernel {

    /**
     * @brief Une instance de @p T par cœur, sans verrou ni allocation.
     *
     * @tparam T Type dupliqué. Doit être constructible sans argument.
     *
     * Invariants : chaque cœur n'accède qu'à sa propre case par Local() ;
     * l'accès aux cases des autres, par For(), est réservé aux opérations qui
     * savent ce qu'elles font — l'équilibrage de charge, par exemple[cite: 59].
     *
     * Propriété : les cases sont statiques et vivent aussi longtemps que le
     * noyau ; aucune n'est jamais libérée[cite: 59].
     *
     * Garanties SMP : aucune synchronisation implicite. Deux cœurs écrivant
     * chacun dans sa case ne se gênent pas ; un cœur écrivant dans celle d'un
     * autre doit se synchroniser lui-même[cite: 59].
     */
    template <typename T>
    class PerCpu {
    public:
        constexpr PerCpu() = default;

        PerCpu(const PerCpu&)            = delete;
        PerCpu& operator=(const PerCpu&) = delete;

        /**
         * @brief La case du cœur courant.
         *
         * Coût : une lecture du registre per-CPU, puis une indexation. Aucun
         * parcours, aucun verrou[cite: 59].
         */
        [[nodiscard]] T& Local() { return m_slots[Topology().Current().Id().Index()].value; }

        /// @copydoc Local
        [[nodiscard]] const T& Local() const {
            return m_slots[Topology().Current().Id().Index()].value;
        }

        /**
         * @brief La case d'un cœur désigné.
         *
         * @param cpu Identifiant logique du cœur.
         * @pre L'identifiant est valide et inférieur à MAX_CPUS[cite: 59].
         */
        [[nodiscard]] T& For(CpuId cpu) {
            KERNEL_REQUIRE(cpu.IsValid() && cpu.Index() < MAX_CPUS,
                           "PerCpu : cœur hors bornes");
            return m_slots[cpu.Index()].value;
        }

        /// @copydoc For
        [[nodiscard]] const T& For(CpuId cpu) const {
            KERNEL_REQUIRE(cpu.IsValid() && cpu.Index() < MAX_CPUS,
                           "PerCpu : cœur hors bornes");
            return m_slots[cpu.Index()].value;
        }

        /// Nombre de cases, indépendant du nombre de cœurs réellement présents[cite: 59].
        [[nodiscard]] static constexpr std::size_t Capacity() { return MAX_CPUS; }

        /**
         * @brief Applique @p action à toutes les cases.
         *
         * Réservé aux parcours d'ensemble — bilan, remise à zéro — jamais au
         * chemin courant, qui doit rester local[cite: 59].
         */
        template <typename Action>
        void ForEach(Action&& action) {
            for (std::size_t index = 0; index < MAX_CPUS; ++index) {
                action(CpuId{static_cast<CpuId::ValueType>(index)}, m_slots[index].value);
            }
        }

    private:
        /**
         * @brief Une case, seule sur sa ligne de cache.
         *
         * Sans cet alignement, deux cœurs mettant à jour leurs compteurs
         * respectifs se disputeraient la même ligne — un ralentissement que rien
         * dans le code ne laisserait deviner[cite: 59].
         */
        struct alignas(CACHE_LINE_SIZE) Slot {
            T value{};
        };

        Slot m_slots[MAX_CPUS]{};
    };

} /* namespace kernel */