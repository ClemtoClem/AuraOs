#include "hal/rtc.hpp"

namespace HAL::Rtc {

namespace {

    /// Jours écoulés avant le premier de chaque mois, année commune.
    constexpr std::uint16_t DAYS_BEFORE_MONTH[12] = {
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334,
    };

    /**
     * @brief Règle grégorienne complète.
     *
     * Divisible par quatre, sauf les siècles, sauf les multiples de quatre
     * cents. Se contenter du premier critère marcherait jusqu'en 2100 — ce qui
     * est précisément le genre d'approximation qui traverse les décennies sans
     * être relue.
     */
    [[nodiscard]] constexpr bool IsLeapYear(std::uint16_t year) {
        return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
    }

} /* namespace */

std::uint64_t ToUnixTime(const DateTime& when) {
    if (!when.IsValid()) {
        return 0;
    }

    // Les années pleines écoulées depuis l'époque, une par une. Le calcul en
    // forme close existe, mais il se relit mal et se vérifie encore moins bien ;
    // cette boucle tourne au plus quelques centaines de fois, une seule fois au
    // démarrage.
    std::uint64_t days = 0;
    for (std::uint16_t year = 1970; year < when.year; ++year) {
        days += IsLeapYear(year) ? 366u : 365u;
    }

    days += DAYS_BEFORE_MONTH[when.month - 1];

    // Le jour bissextile ne compte que passé février de l'année courante.
    if (when.month > 2 && IsLeapYear(when.year)) {
        ++days;
    }

    days += when.day - 1u;

    return ((days * 24ull + when.hour) * 60ull + when.minute) * 60ull + when.second;
}

DateTime FromUnixTime(std::uint64_t seconds) {
    DateTime when{};

    when.second = static_cast<std::uint8_t>(seconds % 60);
    seconds /= 60;
    when.minute = static_cast<std::uint8_t>(seconds % 60);
    seconds /= 60;
    when.hour = static_cast<std::uint8_t>(seconds % 24);

    // Il ne reste que des jours pleins : on les consomme année par année, puis
    // mois par mois. Le même choix que dans `ToUnixTime` — une boucle qui se
    // relit contre une formule close qui ne se vérifie pas.
    std::uint64_t days = seconds / 24;

    std::uint16_t year = 1970;
    for (;;) {
        const std::uint64_t in_year = IsLeapYear(year) ? 366u : 365u;
        if (days < in_year) {
            break;
        }
        days -= in_year;
        ++year;
    }
    when.year = year;

    std::uint8_t month = 1;
    for (; month <= 12; ++month) {
        std::uint64_t in_month = (month == 12)
                                     ? 31u
                                     : DAYS_BEFORE_MONTH[month] - DAYS_BEFORE_MONTH[month - 1];
        if (month == 2 && IsLeapYear(year)) {
            in_month = 29;
        }
        if (days < in_month) {
            break;
        }
        days -= in_month;
    }

    when.month = month;
    when.day   = static_cast<std::uint8_t>(days + 1);

    return when;
}

std::uint64_t UnixTime(void) {
    DateTime now{};
    if (!Read(now)) {
        return 0;
    }
    return ToUnixTime(now);
}

} /* namespace HAL::Rtc */
