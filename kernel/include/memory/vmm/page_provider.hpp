#pragma once

/**
 * @brief Source de trames pour une zone projetee.
 *
 * ## Pourquoi ce contrat vit dans memory/ et non dans fs/
 *
 * Le gestionnaire de memoire doit pouvoir peupler une zone dont le contenu vient
 * d'ailleurs — un fichier, aujourd'hui ; un peripherique, demain. S'il incluait
 * fs/ pour cela, la dependance irait dans le mauvais sens : le sous-système
 * memoire est en dessous du système de fichiers, pas au-dessus.
 *
 * Il declare donc le contrat, et le système de fichiers l'implemente. C'est la
 * meme inversion que pour PageSource ou SwapBackend — a ceci pres que le choix
 * est ici resolu a l'execution, ce qui justifie une table virtuelle.
 */

#include <cstdint>

#include "lib/option.hpp"
#include "memory/core/page.hpp"

namespace kernel::memory {

    class PageProvider {
    public:
        PageProvider()                               = default;
        PageProvider(const PageProvider&)            = delete;
        PageProvider& operator=(const PageProvider&) = delete;

        virtual ~PageProvider() = default;

        /**
         * @brief Trame portant l'octet `offset` du support.
         *
         * @returns NONE si le support n'a rien a cet endroit — au-dela de la fin
         *          d'un fichier, par exemple. La faute devient alors une erreur,
         *          et non une page de zeros silencieuse.
         *
         * @note La trame reste la propriete du support. L'espace d'adressage qui
         *       la projette en prend une reference ; c'est le compteur du jalon 2
         *       qui permet aux deux de la lacher dans n'importe quel ordre.
         */
        [[nodiscard]] virtual lib::Option<PhysicalPage> PageAt(std::uint64_t offset) = 0;
    };

} /* namespace kernel::memory */
