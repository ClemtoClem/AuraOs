#pragma once

/**
 * @file hpet.hpp
 * @brief Compteur haute résolution (High Precision Event Timer).
 *
 * ## Ce qu'il apporte
 *
 * Le PIT 8254 bat à 1 kHz : il ne sait pas dater un événement plus finement
 * qu'à la milliseconde, et son compteur est un entier sur seize bits qui reboucle
 * cinquante-cinq fois par seconde. Le HPET, lui, offre **un compteur monotone de
 * soixante-quatre bits** cadencé à plusieurs dizaines de mégahertz : de quoi
 * dater à la dizaine de nanosecondes, et sans rebouclage avant des siècles.
 *
 * Ce n'est pas une source de *tick* de plus. Le tick d'ordonnancement reste
 * l'affaire du timer par cœur ([§3.4.15](#smp-15)) ; le HPET répond à une autre
 * question — « quelle heure est-il, précisément ? » — que ni le PIT ni un
 * compteur de battements ne savent traiter.
 *
 * ## Ce que ce pilote n'implémente pas
 *
 * Les comparateurs. Le HPET en porte de trois à trente-deux, capables de lever
 * une interruption à une échéance donnée ; ils seraient le socle d'une minuterie
 * à haute résolution et d'échéances par fil. Seul le compteur principal est mis
 * en service ici — c'est ce dont l'horloge monotone a besoin, et rien de plus.
 */

#include <cstdint>

namespace x86_64::Hpet {

    /**
     * @brief Projeter le bloc de registres et lancer le compteur principal.
     *
     * @returns `false` si le firmware ne déclare pas de HPET, si la projection
     *          échoue, ou si le matériel annonce une période absurde. Ce n'est
     *          pas une erreur : l'appelant se rabat alors sur une source de temps
     *          moins fine.
     *
     * @pre Le gestionnaire de mémoire virtuelle est en service : le bloc vit
     *      au-delà de la fenêtre de périphériques projetée à l'identique.
     */
    [[nodiscard]] bool Init(void);

    /// @returns `true` si le compteur est projeté et tourne.
    [[nodiscard]] bool IsAvailable(void);

    /**
     * @brief Valeur courante du compteur principal.
     *
     * Monotone et jamais remise à zéro. Vaut 0 si le HPET n'est pas disponible.
     */
    [[nodiscard]] std::uint64_t Counter(void);

    /// Cadence du compteur, en Hertz. Vaut 0 si le HPET n'est pas disponible.
    [[nodiscard]] std::uint64_t Frequency(void);

} /* namespace x86_64::Hpet */
