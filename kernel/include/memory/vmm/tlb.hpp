#pragma once

/**
 * @brief Invalidation du tampon de traduction.
 *
 * ## Pourquoi un module a part
 *
 * Modifier une table de traduction ne suffit pas : le processeur garde en cache
 * les traductions deja resolues, et continuera de les utiliser. Il faut le lui
 * dire. Sur une machine multi-cœurs, il faut le dire a *tous* les cœurs qui
 * partagent l'espace d'adressage — une operation que la litterature appelle un
 * « TLB shootdown », et qui passe par une interruption inter-processeur.
 *
 * Le mecanisme de notification inter-cœurs est deliberement separe des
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
     * Garanties SMP : `Shootdown` invalide sur le cœur courant, puis demande la
     * meme chose aux autres et **attend leur accuse**. Sans cette attente, elle
     * ne garantirait rien : recycler une trame pendant qu'un autre cœur la
     * traduit encore lui donne le droit d'ecrire dans ce qui sera bientot autre
     * chose.
     */
    template <typename Paging>
    class TlbManager {
    public:
        /// Invalide une seule adresse sur le cœur courant.
        static void InvalidateLocal(VirtualAddress address) {
            Paging::InvalidatePage(address);
        }

        /**
         * @brief Invalide une plage sur le cœur courant.
         *
         * Au-dela d'un certain nombre de pages, une purge globale coute moins
         * cher que les invalidations une à une — le seuil habituel se situe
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

        /// Purge complete du cœur courant.
        static void InvalidateAll() { Paging::InvalidateAll(); }

        /**
         * @brief Invalide tout ce qui appartient à un espace d'adressage.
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
         * @brief Propage l'invalidation a tous les cœurs concernes.
         *
         * Sur une machine à un seul cœur actif, c'est exactement l'invalidation
         * locale. Le jour ou les cœurs secondaires demarreront, c'est ici que
         * partira l'interruption inter-processeur — et nulle part ailleurs, ce
         * qui est tout l'interet de nommer l'operation des maintenant.
         */
        static void Shootdown(VirtualRange range) {
            InvalidateRange(range);
            if (s_remote != nullptr) {
                s_remote(range);
            }
        }

        /// Propagation aux autres cœurs, installee au demarrage du multi-cœur.
        using RemoteShootdown = void (*)(VirtualRange);

        static void SetRemoteShootdown(RemoteShootdown remote) { s_remote = remote; }

    private:
        /// Nulle tant qu'un seul cœur est en ligne : l'operation se reduit alors
        /// exactement à ce qu'elle etait avant l'existence du multi-cœur.
        static inline RemoteShootdown s_remote = nullptr;
    };

} /* namespace kernel::memory */
