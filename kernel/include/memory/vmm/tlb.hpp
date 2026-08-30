#pragma once

/**
 * @brief Invalidation du tampon de traduction.
 *
 * ## Pourquoi un module a part
 *
 * Modifier une table de traduction ne suffit pas : le processeur garde en cache
 * les traductions deja resolues, et continuera de les utiliser. Il faut le lui
 * dire. Sur une machine multi-coeurs, il faut le dire a *tous* les coeurs qui
 * partagent l'espace d'adressage — une operation que la litterature appelle un
 * « TLB shootdown », et qui passe par une interruption inter-processeur.
 *
 * Le mecanisme de notification inter-coeurs est deliberement separe des
 * primitives materielles : le premier releve de l'ordonnancement, les secondes
 * du backend. Les melanger rendrait le portage plus difficile qu'il ne l'est.
 */

#include <cstdint>

#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/vmm/page_table.hpp"

namespace kernel::memory {

    /**
     * @brief Invalidations, parametrees par le backend d'architecture.
     *
     * Garanties SMP : pour l'instant, aucune au-dela du coeur courant. Le noyau
     * ne demarre pas encore les coeurs secondaires ; Shootdown se reduit donc a
     * l'invalidation locale, et le point d'extension est en place.
     */
    template <typename Paging>
    class TlbManager {
    public:
        /// Invalide une seule adresse sur le coeur courant.
        static void InvalidateLocal(VirtualAddress address) {
            Paging::InvalidatePage(address);
        }

        /**
         * @brief Invalide une plage sur le coeur courant.
         *
         * Au-dela d'un certain nombre de pages, une purge globale coute moins
         * cher que les invalidations une a une — le seuil habituel se situe
         * autour de la trentaine, et la reconstruction du tampon est alors moins
         * couteuse que la rafale d'instructions.
         */
        static void InvalidateRange(VirtualRange range) {
            constexpr std::uint64_t INDIVIDUAL_LIMIT = 32;

            const std::uint64_t pages = range.PageCount();
            if (pages == 0) {
                return;
            }
            if (pages > INDIVIDUAL_LIMIT) {
                InvalidateAll();
                return;
            }

            for (std::uint64_t index = 0; index < pages; ++index) {
                Paging::InvalidatePage(range.Start() + index * Page::SIZE);
            }
        }

        /// Purge complete du coeur courant.
        static void InvalidateAll() { Paging::InvalidateAll(); }

        /**
         * @brief Invalide tout ce qui appartient a un espace d'adressage.
         *
         * Les architectures qui etiquettent leurs entrees par ASID — AArch64 et
         * RISC-V — sauraient ne purger que celles-ci. Faute d'ASID attribues, la
         * purge est pour l'instant totale : correcte, simplement plus couteuse.
         */
        static void InvalidateContext(PageTableRoot root) {
            (void)root;
            InvalidateAll();
        }

        /**
         * @brief Propage l'invalidation a tous les coeurs concernes.
         *
         * Sur une machine a un seul coeur actif, c'est exactement l'invalidation
         * locale. Le jour ou les coeurs secondaires demarreront, c'est ici que
         * partira l'interruption inter-processeur — et nulle part ailleurs, ce
         * qui est tout l'interet de nommer l'operation des maintenant.
         */
        static void Shootdown(VirtualRange range) { InvalidateRange(range); }
    };

} /* namespace kernel::memory */
