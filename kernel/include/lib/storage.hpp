#pragma once

/**
 * @brief Allocation infaillible pour les conteneurs de lib/.
 *
 * ## Le contrat
 *
 * `Allocate` rend toujours un bloc utilisable. Elle ne rend jamais `nullptr` :
 * si le tas est epuise, elle arrete le noyau en nommant le conteneur et la
 * taille demandee.
 *
 * ## Pourquoi arreter plutot que rapporter
 *
 * Un conteneur qui rapporte l'echec oblige chacun de ses appelants à le
 * traiter, jusqu'au dernier. Un conteneur qui l'ignore — ce que faisaient
 * `Vector` et `String` — ecrit a l'adresse zero et corrompt la machine sans
 * rien dire. Entre les deux, un noyau qui n'a ni memoire virtuelle utilisateur
 * ni possibilite de tuer un processus pour se soulager n'a pas de troisieme
 * voie : l'epuisement du tas y est un etat dont on ne revient pas.
 *
 * L'arret est donc la seule reponse qui soit à la fois honnete et sure. Elle
 * transforme une corruption silencieuse en un message precis.
 *
 * > **Consequence a assumer.** Un chemin de code qui doit survivre a
 * > l'epuisement — l'ecriture dans un fichier, qui doit pouvoir rapporter
 * > « plus de place » — ne peut pas s'appuyer sur ces conteneurs. Il lui faut
 * > `MemoryResult` et une gestion explicite. Ce n'est pas une lacune de `Vector`
 * > mais la limite de son contrat, et elle doit etre connue avant de l'employer.
 *
 * ## Pourquoi un fichier separe
 *
 * Meme raison que `contract.hpp` : les en-tetes de `lib/` restent independants
 * de `kernel/memory.hpp`, qui traine le tas et ses surcharges derriere lui.
 */

#include <cstddef>

namespace aura::kernel::lib::storage {

    /**
     * @brief Alloue un bloc, ou arrete le noyau.
     *
     * @param bytes     Taille demandee, en octets. Zero rend `nullptr`, seul cas
     *                  ou la fonction n'alloue pas — un conteneur vide n'a pas
     *                  besoin de memoire, et lui en donner en couterait à chaque
     *                  declaration.
     * @param alignment Alignement exige, une puissance de deux.
     * @param what      Nom du conteneur, pour le diagnostic.
     *
     * @returns Un bloc d'au moins `bytes` octets, jamais `nullptr` si `bytes`
     *          n'est pas nul.
     */
    [[nodiscard]] void* Allocate(std::size_t bytes, std::size_t alignment,
                                 const char* what);

    /// Rend un bloc obtenu d'Allocate. Tolere `nullptr`.
    void Release(void* block, std::size_t alignment);

    /// Recopie `bytes` octets. Existe pour eviter d'inclure kernel/memory.hpp.
    void Copy(void* destination, const void* source, std::size_t bytes);

    /// Recopie `bytes` octets, y compris lorsque les deux plages se recouvrent.
    void Move(void* destination, const void* source, std::size_t bytes);

    /**
     * @brief Verifie qu'un nombre d'elements peut etre converti en octets.
     *
     * `count * sizeof(T)` deborde silencieusement pour un `count` absurde, et le
     * bloc alloue serait alors bien plus petit que le tableau qu'on croit y
     * ranger. La verification est faite une fois, ici.
     */
    [[nodiscard]] std::size_t ByteSize(std::size_t count, std::size_t element_size,
                                       const char* what);

} /* namespace aura::kernel::lib::storage */
