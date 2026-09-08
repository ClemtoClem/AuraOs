#include "hal/rtc.hpp"

#include "hal/io.hpp"

namespace HAL::Rtc {

namespace {

    /**
     * @brief Goldfish RTC de la machine `virt` de QEMU.
     *
     * Il rend des **nanosecondes** depuis l'époque, sur soixante-quatre bits
     * répartis en deux registres de trente-deux. La lecture n'est donc pas
     * atomique, et l'ordre compte : lire la moitié basse **verrouille** la haute,
     * qui reste figée jusqu'à ce qu'on la lise. L'ordre inverse laisserait passer
     * une retenue entre les deux, et l'horloge sauterait de quatre secondes.
     */
    constexpr HAL::VirtAddr BASE = 0x0010'1000;

    constexpr HAL::VirtAddr REG_TIME_LOW  = BASE + 0x00;
    constexpr HAL::VirtAddr REG_TIME_HIGH = BASE + 0x04;

    constexpr std::uint64_t NANOSECONDS_PER_SECOND = 1'000'000'000ull;

    bool g_available = false;

} /* namespace */

bool Init(void) {
    // Le circuit n'a pas de registre d'identification. On le juge sur ce qu'il
    // rend : une date postérieure à l'an 2000 et antérieure à 2100. Un bus non
    // câblé donnerait zéro ou tout à un, et les deux tombent hors de cette borne.
    const std::uint64_t low  = HAL::IO::MmioRead32(REG_TIME_LOW);
    const std::uint64_t high = HAL::IO::MmioRead32(REG_TIME_HIGH);
    const std::uint64_t seconds = ((high << 32) | low) / NANOSECONDS_PER_SECOND;

    constexpr std::uint64_t AN_2000 = 946'684'800ull;
    constexpr std::uint64_t AN_2100 = 4'102'444'800ull;

    g_available = seconds > AN_2000 && seconds < AN_2100;
    return g_available;
}

bool IsAvailable(void) {
    return g_available;
}

const char* Name(void) {
    return g_available ? "Goldfish RTC" : "aucun";
}

bool Read(DateTime& out) {
    if (!g_available) {
        return false;
    }

    // La moitié basse d'abord : elle verrouille la haute.
    const std::uint64_t low  = HAL::IO::MmioRead32(REG_TIME_LOW);
    const std::uint64_t high = HAL::IO::MmioRead32(REG_TIME_HIGH);

    out = FromUnixTime(((high << 32) | low) / NANOSECONDS_PER_SECOND);
    return out.IsValid();
}

} /* namespace HAL::Rtc */
