#pragma once

/**
 * @file timezone.hpp
 * @brief Fuseaux horaires : zones nommees et decalages `UTC±HH:MM`.
 *
 * L'horloge materielle (RTC) est en UTC. Le fuseau choisi ne fait que
 * decaler l'heure affichee. Les zones sont nommees comme la base IANA
 * (`Europe/Paris`) mais portent leur **decalage standard** : l'heure d'ete
 * n'est pas appliquee (pas de base de regles embarquee). Un decalage libre
 * `UTC+05:30` est aussi accepte.
 */

#include <cstddef>
#include <cstdint>

#include "lib/text.hpp"

namespace aura::config::timezone {

    struct Zone {
        const char* id;      ///< `Europe/Paris`
        const char* city;    ///< libelle court
        std::int16_t offset; ///< minutes a ajouter a l'UTC
    };

    [[nodiscard]] std::size_t Count();
    [[nodiscard]] const Zone& At(std::size_t index);

    /**
     * @brief Decalage d'une zone nommee ou d'un `UTC±HH[:MM]`.
     * @returns `false` si `id` n'est ni l'un ni l'autre (entree refusee).
     */
    [[nodiscard]] bool OffsetOf(aura::kernel::lib::StringView id, std::int32_t& minutes);

    /// `true` si `id` est un fuseau valide (zone connue ou decalage borne a ±14 h).
    [[nodiscard]] inline bool IsValid(aura::kernel::lib::StringView id) {
        std::int32_t ignored = 0;
        return OffsetOf(id, ignored);
    }

    /// `UTC+01:00`, `UTC-03:30`, `UTC`.
    void FormatOffset(std::int32_t minutes, aura::kernel::lib::BasicText<16>& output);

    /// Applique le decalage a une date UTC (heure, minute, jour, mois, annee).
    struct LocalTime {
        std::uint32_t year = 1970;
        std::uint32_t month = 1;
        std::uint32_t day = 1;
        std::uint32_t hour = 0;
        std::uint32_t minute = 0;
    };
    [[nodiscard]] LocalTime ToLocal(LocalTime utc, std::int32_t offset_minutes);

} /* namespace aura::config::timezone */
