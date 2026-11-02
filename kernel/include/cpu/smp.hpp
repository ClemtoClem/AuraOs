#pragma once

/**
 * @file smp.hpp
 * @brief Démarrage des cœurs secondaires.
 *
 * ## Le principe
 *
 * Le noyau générique décrit ce qu'il veut : « démarre ce cœur, avec cette pile,
 * à ce point d'entrée »[cite: 61]. Le backend d'architecture sait comment le demander au
 * matériel — séquence INIT-SIPI-SIPI sur x86_64, appel PSCI sur AArch64,
 * extension HSM du firmware SBI sur RISC-V[cite: 61]. Aucun de ces trois noms n'apparaît
 * hors de `arch/`[cite: 61].
 *
 * ## Les cœurs démarrent un à un
 *
 * Le cœur d'amorçage réveille un secondaire, attend qu'il se déclare en ligne,
 * puis passe au suivant[cite: 61]. C'est plus lent qu'un réveil en masse, et c'est le bon
 * choix : le cœur qui démarre doit savoir quel CpuLocal lui appartient, et un
 * démarrage sérialisé rend cette désignation triviale au lieu d'exiger un
 * protocole d'attribution entre cœurs qui n'ont encore aucun moyen de
 * communiquer[cite: 61].
 *
 * ## Ce qui doit être publié avant le réveil
 *
 * La pile du cœur secondaire, son CpuLocal et les tables de traduction sont
 * écrits par le cœur d'amorçage *avant* l'appel au backend[cite: 61]. Le réveil comporte
 * la barrière nécessaire : sans elle, le cœur réveillé pourrait lire une pile
 * dont l'adresse n'a pas encore quitté le cache du cœur d'amorçage[cite: 61].
 */

#include <concepts>
#include <cstddef>
#include <cstdint>

#include "cpu/cpu_id.hpp"
#include "memory/core/address.hpp"

namespace kernel {

    /**
     * @brief Ce qu'un backend de démarrage doit savoir faire.
     *
     * Le contrat ne parle que d'identifiants **matériels** : la traduction vers
     * les identifiants logiques appartient à CpuTopology, seule détentrice de la
     * correspondance[cite: 61]. Un backend qui exposerait aussi un `CpuCount()` créerait
     * une seconde source de vérité[cite: 61].
     */
    template <typename T>
    concept SmpBackend = requires(HardwareCpuId hardware,
                                  memory::PhysicalAddress entry,
                                  memory::VirtualAddress stack) {
        /// Prépare ce que le réveil exigera. `false` si le SMP est impossible[cite: 61].
        { T::Prepare() } -> std::same_as<bool>;

        /// Réveille un cœur. `false` si le matériel ou le firmware a refusé[cite: 61].
        { T::Start(hardware, entry, stack) } -> std::same_as<bool>;

        /// Identifiant matériel du cœur courant, lu du matériel lui-même[cite: 61].
        { T::CurrentHardwareId() } -> std::same_as<HardwareCpuId>;

        /**
         * @brief Adresse à laquelle un cœur réveillé doit commencer.
         *
         * Le contenu de cette adresse est propre à l'architecture — un
         * trampoline 16 bits sur x86_64, quelques instructions sur les deux
         * autres — mais son rôle est le même partout : amener le cœur dans un
         * état où SecondaryEntry peut s'exécuter[cite: 61].
         */
        { T::Trampoline() } -> std::same_as<memory::PhysicalAddress>;

        /// Met en service la réception des IPI sur le cœur courant[cite: 61].
        { T::InitialiseIpi() } -> std::same_as<bool>;

        /// Fait interrompre un cœur. Le motif voyage par la mémoire partagée[cite: 61].
        { T::SendIpi(hardware) } -> std::same_as<void>;
    };

    /**
     * @brief Point d'entrée commun des cœurs secondaires.
     *
     * Appelé par le trampoline de chaque architecture, une fois le cœur amené
     * dans un état où du C++ peut s'exécuter : pile installée, mode 64 bits[cite: 61].
     * Tout ce qui suit est identique sur les trois architectures[cite: 61].
     *
     * @param hardware_id Identifiant matériel du cœur, tel que le firmware ou
     *                    le trampoline l'a déterminé[cite: 61].
     */
    extern "C" [[noreturn]] void SecondaryEntry(std::uint64_t hardware_id);

    /**
     * @brief Réveille tous les cœurs que le firmware a déclarés.
     *
     * @returns Nombre de cœurs en ligne à l'issue, cœur d'amorçage compris[cite: 61].
     *
     * @post Les cœurs qui n'ont pas répondu dans le délai imparti sont laissés
     *       en Offline plutôt que d'être attendus indéfiniment : une machine
     *       amputée d'un cœur vaut mieux qu'une machine bloquée[cite: 61].
     */
    std::size_t StartSecondaryCpus();

    /// Travail qu'un cœur secondaire peut exécuter à la demande[cite: 61].
    using SecondaryWork = void (*)();

    /**
     * @brief Boucle d'attente des cœurs secondaires.
     *
     * Provisoire, et assumée comme telle : elle tient la place de l'ordonnanceur
     * jusqu'à ce qu'il existe[cite: 61]. Elle suffit à prouver que les cœurs exécutent
     * réellement du code — ce qu'aucun compteur d'état ne démontre[cite: 61].
     */
    [[noreturn]] void SecondaryLoop();

    /**
     * @brief Traite le travail confié aux cœurs secondaires, sans attendre.
     *
     * Appelée par le fil de repos : un cœur au repos doit rester utile[cite: 61]. Rend la
     * main immédiatement s'il n'y a rien à faire[cite: 61].
     *
     * @returns `true` si un travail a été exécuté[cite: 61].
     */
    bool ServiceSecondaryWork();

    /**
     * @brief Fait exécuter `work` par tous les cœurs secondaires en ligne.
     *
     * @returns Nombre de cœurs qui l'ont terminée. Un cœur qui ne répond pas
     *          dans le délai imparti n'est pas attendu indéfiniment[cite: 61].
     *
     * @note Bloque le cœur appelant jusqu'à l’achèvement. C'est une primitive
     *       de test et d'amorçage, pas un ordonnanceur[cite: 61].
     */
    std::size_t RunOnSecondaries(SecondaryWork work);

    /// Pile allouée à chaque cœur secondaire[cite: 61].
    inline constexpr std::size_t SECONDARY_STACK_SIZE = 16 * 1024;

} /* namespace kernel */