#pragma once

/**
 * @brief Invalidation du tampon de traduction.
 *
 * ## Pourquoi un module à part
 * Modifier une table de traduction ne suffit pas : le processeur garde en cache
 * les traductions déjà résolues, et continuera de les utiliser. Il faut le lui
 * dire. Sur une machine multi-cœurs, il faut le dire à *tous* les cœurs qui
 * partagent l'espace d'adressage — une opération que la littérature appelle un
 * « TLB shootdown », et qui passe par une interruption inter-processeur.
 *
 * Le mécanisme de notification inter-cœurs est délibérément séparé des
 * primitives matérielles : le premier relève de l'ordonnancement, les secondes
 * du backend. Les mélanger rendrait le portage plus difficile qu'il ne l'est.
 */

#include <cstdint>

#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/vmm/page_table.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Invalidations, paramétrées par le backend d'architecture.
     *
     * Garanties SMP : `Shootdown` invalide sur le cœur courant, puis demande la
     * même chose aux autres et **attend leur accusé**. Sans cette attente, elle
     * ne garantirait rien : recycler une trame pendant qu'un autre cœur la
     * traduit encore lui donne le droit d'écrire dans ce qui sera bientôt autre
     * chose.
     */
    template <typename Paging>
    class TlbManager {
    public:
        // Invalide une seule adresse sur le cœur courant.
        static void InvalidateLocal(VirtualAddress address) {
            Paging::InvalidatePage(address);
        }

        /**
         * @brief Invalide une plage sur le cœur courant.
         * 
         * Au-delà d'un certain nombre de pages, une purge globale coûte moins
         * cher que les invalidations une à une — le seuil habituel se situe
         * autour de la trentaine, et la reconstruction du tampon est alors moins
         * coûteuse que la rafale d'instructions.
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

        // Purge complète du cœur courant.
        static void InvalidateAll() { Paging::InvalidateAll(); }

        /**
         * @brief Invalide tout ce qui appartient à un espace d'adressage.
         * 
         * Les architectures qui étiquettent leurs entrées par ASID — AArch64 et
         * RISC-V — sauraient ne purger que celles-ci. Faute d'ASID attribués, la
         * purge est pour l'instant totale : correcte, simplement plus coûteuse.
         */
        static void InvalidateContext(PageTableRoot root) {
            (void)root;
            InvalidateAll();
        }

        /**
         * @brief Propage l'invalidation à tous les cœurs concernés.
         * 
         * Sur une machine à un seul cœur actif, c'est exactement l'invalidation
         * locale. Le jour où les cœurs secondaires démarreront, c'est ici que
         * partira l'interruption inter-processeur — et nulle part ailleurs, ce
         * qui est tout l'intérêt de nommer l'opération dès maintenant.
         */
        static void Shootdown(VirtualRange range) {
            InvalidateRange(range);
            if (s_remote != nullptr) {
                s_remote(range);
            }
        }

        // Propagation aux autres cœurs, installée au démarrage du multi-cœur.
        using RemoteShootdown = void (*)(VirtualRange);
        static void SetRemoteShootdown(RemoteShootdown remote) { s_remote = remote; }

    private:
        // Nulle tant qu'un seul cœur est en ligne : l'opération se réduit alors
        // exactement à ce qu'elle était avant l'existence du multi-cœur.
        static inline RemoteShootdown s_remote = nullptr;
    };

} /* namespace aura::kernel::memory */