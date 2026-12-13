#pragma once

/**
 * @brief Source de trames pour une zone projetée.
 *
 * ## Pourquoi ce contrat vit dans memory/ et non dans fs/
 * Le gestionnaire de mémoire doit pouvoir peupler une zone dont le contenu vient
 * d'ailleurs — un fichier, aujourd'hui ; un périphérique, demain. S'il incluait
 * fs/ pour cela, la dépendance irait dans le mauvais sens : le sous-système
 * mémoire est en dessous du système de fichiers, pas au-dessus.
 *
 * Il déclare donc le contrat, et le système de fichiers l'implémente. C'est la
 * même inversion que pour PageSource ou SwapBackend — à ceci près que le choix
 * est ici résolu à l'exécution, ce qui justifie une table virtuelle.
 */

#include <cstdint>

#include "lib/option.hpp"
#include "memory/core/page.hpp"

namespace aura::kernel::memory {

    class PageProvider {
    public:
        PageProvider()                               = default;
        PageProvider(const PageProvider&)            = delete;
        PageProvider& operator=(const PageProvider&) = delete;

        virtual ~PageProvider() = default;

        /**
         * @brief Trame portant l'octet `offset` du support.
         * 
         * @returns NONE si le support n'a rien à cet endroit — au-delà de la fin
         *          d'un fichier, par exemple. La faute devient alors une erreur,
         *          et non une page de zéros silencieuse.
         * 
         * @note La trame reste la propriété du support. L'espace d'adressage qui
         *       la projette en prend une référence ; c'est le compteur du jalon 2
         *       qui permet aux deux de la lâcher dans n'importe quel ordre.
         */
        [[nodiscard]] virtual lib::Option<PhysicalPage> PageAt(std::uint64_t offset) = 0;
    };

} /* namespace aura::kernel::memory */