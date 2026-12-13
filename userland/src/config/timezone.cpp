#include "config/timezone.hpp"

namespace aura::config::timezone {

namespace {

    constexpr Zone ZONES[] = {
        {"UTC", "UTC", 0},
        {"Europe/London", "Londres, Lisbonne", 0},
        {"Europe/Paris", "Paris, Bruxelles", 60},
        {"Europe/Berlin", "Berlin, Rome, Madrid", 60},
        {"Africa/Lagos", "Lagos, Alger", 60},
        {"Europe/Athens", "Athenes, Helsinki", 120},
        {"Africa/Cairo", "Le Caire", 120},
        {"Africa/Johannesburg", "Johannesburg", 120},
        {"Europe/Moscow", "Moscou, Istanbul", 180},
        {"Asia/Dubai", "Dubai", 240},
        {"Asia/Karachi", "Karachi", 300},
        {"Asia/Kolkata", "Bombay, New Delhi", 330},
        {"Asia/Bangkok", "Bangkok, Jakarta", 420},
        {"Asia/Shanghai", "Pekin, Singapour", 480},
        {"Asia/Tokyo", "Tokyo, Seoul", 540},
        {"Australia/Sydney", "Sydney", 600},
        {"Pacific/Noumea", "Noumea", 660},
        {"Pacific/Auckland", "Auckland", 720},
        {"Atlantic/Azores", "Acores", -60},
        {"America/Sao_Paulo", "Sao Paulo, Buenos Aires", -180},
        {"America/Halifax", "Halifax", -240},
        {"America/New_York", "New York, Montreal", -300},
        {"America/Chicago", "Chicago, Mexico", -360},
        {"America/Denver", "Denver", -420},
        {"America/Los_Angeles", "Los Angeles, Vancouver", -480},
        {"Pacific/Honolulu", "Honolulu", -600},
        {"Pacific/Tahiti", "Papeete", -600},
    };

    constexpr std::int32_t LIMIT = 14 * 60;

    [[nodiscard]] bool Digits(aura::kernel::lib::StringView text, std::size_t from, std::size_t count,
                              std::int32_t& value) {
        value = 0;
        if (from + count > text.Size()) return false;
        for (std::size_t index = from; index < from + count; ++index) {
            if (text[index] < '0' || text[index] > '9') return false;
            value = value * 10 + (text[index] - '0');
        }
        return true;
    }

    [[nodiscard]] bool IsLeap(std::uint32_t year) {
        return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    }

    [[nodiscard]] std::uint32_t DaysIn(std::uint32_t month, std::uint32_t year) {
        constexpr std::uint32_t DAYS[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        if (month == 2 && IsLeap(year)) return 29;
        return month >= 1 && month <= 12 ? DAYS[month - 1] : 30;
    }

} /* namespace */

std::size_t Count() { return sizeof(ZONES) / sizeof(ZONES[0]); }

const Zone& At(std::size_t index) { return ZONES[index < Count() ? index : 0]; }

bool OffsetOf(aura::kernel::lib::StringView id, std::int32_t& minutes) {
    minutes = 0;
    for (const Zone& zone : ZONES) {
        if (id == aura::kernel::lib::StringView{zone.id}) {
            minutes = zone.offset;
            return true;
        }
    }
    // UTC±H, UTC±HH, UTC±HH:MM
    if (id.Size() < 5 || !id.StartsWith(aura::kernel::lib::StringView{"UTC"})) return false;
    const char sign = id[3];
    if (sign != '+' && sign != '-') return false;
    std::size_t hour_digits = 0;
    while (4 + hour_digits < id.Size() && hour_digits < 3 && id[4 + hour_digits] != ':') {
        ++hour_digits;
    }
    if (hour_digits == 0 || hour_digits > 2) return false;
    std::int32_t hours = 0;
    std::int32_t extra = 0;
    if (!Digits(id, 4, hour_digits, hours)) return false;
    const std::size_t after = 4 + hour_digits;
    if (after != id.Size()) {
        if (id[after] != ':' || after + 3 != id.Size() || !Digits(id, after + 1, 2, extra)) {
            return false;
        }
        if (extra != 0 && extra != 15 && extra != 30 && extra != 45) return false;
    }
    const std::int32_t total = hours * 60 + extra;
    if (total > LIMIT) return false;
    minutes = sign == '-' ? -total : total;
    return true;
}

void FormatOffset(std::int32_t minutes, aura::kernel::lib::BasicText<16>& output) {
    output.Assign("UTC");
    if (minutes == 0) return;
    output.Append(minutes < 0 ? '-' : '+');
    const std::int32_t absolute = minutes < 0 ? -minutes : minutes;
    const auto hours = static_cast<std::uint32_t>(absolute / 60);
    const auto rest = static_cast<std::uint32_t>(absolute % 60);
    if (hours < 10) output.Append('0');
    output.AppendUnsigned(hours);
    output.Append(':');
    if (rest < 10) output.Append('0');
    output.AppendUnsigned(rest);
}

LocalTime ToLocal(LocalTime utc, std::int32_t offset_minutes) {
    std::int32_t total = static_cast<std::int32_t>(utc.hour * 60 + utc.minute) + offset_minutes;
    LocalTime local = utc;
    if (total < 0) {
        total += 24 * 60;
        if (local.day > 1) {
            --local.day;
        } else {
            local.month = local.month > 1 ? local.month - 1 : 12;
            if (local.month == 12) --local.year;
            local.day = DaysIn(local.month, local.year);
        }
    } else if (total >= 24 * 60) {
        total -= 24 * 60;
        if (local.day < DaysIn(local.month, local.year)) {
            ++local.day;
        } else {
            local.day = 1;
            local.month = local.month < 12 ? local.month + 1 : 1;
            if (local.month == 1) ++local.year;
        }
    }
    local.hour = static_cast<std::uint32_t>(total / 60);
    local.minute = static_cast<std::uint32_t>(total % 60);
    return local;
}

} /* namespace aura::config::timezone */
