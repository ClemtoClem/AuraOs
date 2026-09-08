#pragma once

/**
 * @brief Horloge temps réel : la date et l'heure du monde.
 *
 * ## Ce qu'elle apporte, et que rien d'autre ne donne
 *
 * Le noyau sait compter depuis son propre démarrage — `HAL::Timer::Ticks`, son
 * compteur monotone — et c'est tout. Il ne sait pas **quel jour on est**. Aucun
 * compteur libre ne le lui dira : il faut une pile de sauvegarde et un circuit
 * qui continue de tourner machine éteinte.
 *
 * Sans cela, pas d'horodatage de fichier, pas de date de dernière modification,
 * pas de journal exploitable après coup. C'est un manque que la couche de
 * fichiers finira par rencontrer.
 *
 * ## Elle se lit une fois
 *
 * Le circuit tient l'heure à la seconde, et son accès coûte cher — des
 * lectures de ports d'E/S sur x86, une projection mémoire ailleurs. L'usage
 * attendu est de le lire **au démarrage** pour caler une origine, puis de
 * compter les secondes avec le compteur monotone, bien plus fin et bien moins
 * coûteux. La HAL n'impose rien de tout cela : elle rend la lecture.
 *
 * ## Le matériel, par architecture
 *
 * | Architecture | Circuit | Accès |
 * | --- | --- | --- |
 * | x86_64 | MC146818 (« CMOS ») | ports d'E/S 0x70 et 0x71, valeurs en BCD |
 * | AArch64 | PL031 | projection mémoire, secondes depuis l'époque |
 * | RISC-V 64 | Goldfish RTC | projection mémoire, nanosecondes depuis l'époque |
 */

#include "types.hpp"

namespace HAL::Rtc {

    /**
     * @brief Une date et une heure, en temps universel.
     *
     * Aucun fuseau, aucune heure d'été : le circuit ne sait rien de tout cela,
     * et le noyau n'a pas à en décider. La conversion est l'affaire de qui
     * affiche.
     */
    struct DateTime {
        std::uint16_t year   = 0;  ///< Année pleine (2026, et non 26)
        std::uint8_t  month  = 0;  ///< 1 à 12
        std::uint8_t  day    = 0;  ///< 1 à 31
        std::uint8_t  hour   = 0;  ///< 0 à 23
        std::uint8_t  minute = 0;  ///< 0 à 59
        std::uint8_t  second = 0;  ///< 0 à 59

        /// @returns `true` si tous les champs sont dans leurs bornes.
        [[nodiscard]] constexpr bool IsValid() const {
            return year >= 1970 && month >= 1 && month <= 12 && day >= 1 &&
                   day <= 31 && hour <= 23 && minute <= 59 && second <= 59;
        }
    };

    /**
     * @brief Reconnaître le circuit et le préparer à être lu.
     *
     * @returns `false` si la machine n'en expose pas, ou si ce qu'elle expose
     *          n'est pas exploitable. Ce n'est pas fatal : un noyau sans date
     *          fonctionne, il ne sait simplement pas horodater.
     */
    bool Init(void);

    /// @returns `true` si une date peut être lue.
    [[nodiscard]] bool IsAvailable(void);

    /// Nom du circuit reconnu, pour le journal d'amorçage.
    [[nodiscard]] const char* Name(void);

    /**
     * @brief Lire la date et l'heure courantes.
     *
     * @param[out] out Rempli seulement en cas de succès.
     * @returns `false` si aucun circuit n'est disponible, ou si la lecture n'a
     *          pas pu être obtenue de façon cohérente.
     */
    [[nodiscard]] bool Read(DateTime& out);

    /**
     * @brief Secondes écoulées depuis le 1er janvier 1970, en temps universel.
     *
     * @returns 0 si la date n'est pas lisible — valeur qu'aucune date réelle ne
     *          prendra, l'époque étant révolue depuis longtemps.
     */
    [[nodiscard]] std::uint64_t UnixTime(void);

    /**
     * @brief Convertit une date en secondes depuis l'époque.
     *
     * Exposée séparément parce qu'elle est purement arithmétique : elle ne
     * touche à aucun matériel, et se teste donc sur des dates connues sans avoir
     * besoin d'un circuit.
     */
    [[nodiscard]] std::uint64_t ToUnixTime(const DateTime& when);

    /**
     * @brief Convertit des secondes depuis l'époque en date.
     *
     * Réciproque de `ToUnixTime`. Les circuits d'AArch64 et de RISC-V rendent
     * directement un temps depuis l'époque — c'est le x86 et son MC146818 qui
     * font exception en livrant des champs séparés. La conversion vit donc ici,
     * partagée, plutôt que d'être réécrite dans chacun des deux.
     */
    [[nodiscard]] DateTime FromUnixTime(std::uint64_t seconds);

} /* namespace HAL::Rtc */
