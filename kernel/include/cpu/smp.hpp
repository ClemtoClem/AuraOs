#pragma once

/**
 * @brief Demarrage des cœurs secondaires.
 *
 * ## Le principe
 *
 * Le noyau generique decrit ce qu'il veut : « demarre ce cœur, avec cette pile,
 * à ce point d'entree ». Le backend d'architecture sait comment le demander au
 * materiel — sequence INIT-SIPI-SIPI sur x86_64, appel PSCI sur AArch64,
 * extension HSM du firmware SBI sur RISC-V. Aucun de ces trois noms n'apparait
 * hors de `arch/`.
 *
 * ## Les cœurs demarrent un à un
 *
 * Le cœur d'amorçage reveille un secondaire, attend qu'il se declare en ligne,
 * puis passe au suivant. C'est plus lent qu'un réveil en masse, et c'est le bon
 * choix : le cœur qui demarre doit savoir quel CpuLocal lui appartient, et un
 * demarrage serialise rend cette designation triviale au lieu d'exiger un
 * protocole d'attribution entre cœurs qui n'ont encore aucun moyen de
 * communiquer.
 *
 * ## Ce qui doit etre publie avant le réveil
 *
 * La pile du cœur secondaire, son CpuLocal et les tables de traduction sont
 * ecrits par le cœur d'amorçage *avant* l'appel au backend. Le réveil comporte
 * la barriere necessaire : sans elle, le cœur reveille pourrait lire une pile
 * dont l'adresse n'a pas encore quitte le cache du cœur d'amorçage.
 */

#include <concepts>
#include <cstddef>
#include <cstdint>

#include "cpu/cpu_id.hpp"
#include "memory/core/address.hpp"

namespace kernel {

    /**
     * @brief Ce qu'un backend de demarrage doit savoir faire.
     *
     * Le contrat ne parle que d'identifiants **materiels** : la traduction vers
     * les identifiants logiques appartient a CpuTopology, seule detentrice de la
     * correspondance. Un backend qui exposerait aussi un `CpuCount()` creerait
     * une seconde source de verite.
     */
    template <typename T>
    concept SmpBackend = requires(HardwareCpuId hardware,
                                  memory::PhysicalAddress entry,
                                  memory::VirtualAddress stack) {
        /// Prepare ce que le réveil exigera. `false` si le SMP est impossible.
        { T::Prepare() } -> std::same_as<bool>;

        /// Reveille un cœur. `false` si le materiel ou le firmware a refuse.
        { T::Start(hardware, entry, stack) } -> std::same_as<bool>;

        /// Identifiant materiel du cœur courant, lu du materiel lui-meme.
        { T::CurrentHardwareId() } -> std::same_as<HardwareCpuId>;

        /**
         * @brief Adresse a laquelle un cœur reveille doit commencer.
         *
         * Le contenu de cette adresse est propre a l'architecture — un
         * trampoline 16 bits sur x86_64, quelques instructions sur les deux
         * autres — mais son role est le meme partout : amener le cœur dans un
         * état ou SecondaryEntry peut s'executer.
         */
        { T::Trampoline() } -> std::same_as<memory::PhysicalAddress>;

        /// Met en service la reception des IPI sur le coeur courant.
        { T::InitialiseIpi() } -> std::same_as<bool>;

        /// Fait interrompre un coeur. Le motif voyage par la memoire partagee.
        { T::SendIpi(hardware) } -> std::same_as<void>;
    };

    /**
     * @brief Point d'entree commun des cœurs secondaires.
     *
     * Appelé par le trampoline de chaque architecture, une fois le cœur amène
     * dans un état ou du C++ peut s'executer : pile installée, mode 64 bits.
     * Tout ce qui suit est identique sur les trois architectures.
     *
     * @param hardware_id Identifiant materiel du cœur, tel que le firmware ou
     *                    le trampoline l'a determine.
     */
    extern "C" [[noreturn]] void SecondaryEntry(std::uint64_t hardware_id);

    /**
     * @brief Reveille tous les cœurs que le firmware a declares.
     *
     * @returns Nombre de cœurs en ligne a l'issue, cœur d'amorçage compris.
     *
     * @post Les cœurs qui n'ont pas repondu dans le delai imparti sont laisses
     *       en Offline plutot que d'etre attendus indéfiniment : une machine
     *       amputee d'un cœur vaut mieux qu'une machine bloquee.
     */
    std::size_t StartSecondaryCpus();

    /// Travail qu'un cœur secondaire peut executer à la demande.
    using SecondaryWork = void (*)();

    /**
     * @brief Boucle d'attente des cœurs secondaires.
     *
     * Provisoire, et assumée comme telle : elle tient la place de l'ordonnanceur
     * jusqu'à ce qu'il existe. Elle suffit a prouver que les cœurs exécutent
     * réellement du code — ce qu'aucun compteur d'état ne démontre.
     */
    [[noreturn]] void SecondaryLoop();

    /**
     * @brief Traite le travail confié aux cœurs secondaires, sans attendre.
     *
     * Appelée par le fil de repos : un cœur au repos doit rester utile. Rend la
     * main immédiatement s'il n'y a rien à faire.
     *
     * @returns `true` si un travail a été exécuté.
     */
    bool ServiceSecondaryWork();

    /**
     * @brief Fait executer `work` par tous les cœurs secondaires en ligne.
     *
     * @returns Nombre de cœurs qui l'ont terminee. Un cœur qui ne répond pas
     *          dans le delai imparti n'est pas attendu indéfiniment.
     *
     * @note Bloque le cœur appelant jusqu'a l’achèvement. C'est une primitive
     *       de test et d'amorçage, pas un ordonnanceur.
     */
    std::size_t RunOnSecondaries(SecondaryWork work);

    /// Pile allouee à chaque cœur secondaire.
    inline constexpr std::size_t SECONDARY_STACK_SIZE = 16 * 1024;

} /* namespace kernel */
