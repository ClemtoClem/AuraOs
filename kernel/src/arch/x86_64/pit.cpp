#include "pit.hpp"

#include "hal/io.hpp"

namespace x86_64::PIT {

namespace {

    constexpr std::uint16_t CHANNEL0_DATA = 0x40;
    constexpr std::uint16_t COMMAND       = 0x43;

    // Mot de commande : canal 0, accès octet bas puis haut, mode 3 (onde carrée),
    // compteur binaire.
    constexpr std::uint8_t COMMAND_WORD = 0x36;

} /* namespace */

std::uint32_t Init(std::uint32_t frequency_hz) {
    if (frequency_hz < MIN_FREQUENCY || frequency_hz > MAX_FREQUENCY) {
        return 0;
    }

    // Le diviseur est sur 16 bits ; la valeur 0 y représente 65536.
    std::uint32_t divisor = BASE_FREQUENCY / frequency_hz;
    if (divisor > 0xFFFF) {
        divisor = 0xFFFF;
    }
    if (divisor == 0) {
        divisor = 1;
    }

    HAL::IO::PortOut8(COMMAND, COMMAND_WORD);
    HAL::IO::PortOut8(CHANNEL0_DATA, static_cast<std::uint8_t>(divisor & 0xFF));
    HAL::IO::PortWait();
    HAL::IO::PortOut8(CHANNEL0_DATA, static_cast<std::uint8_t>((divisor >> 8) & 0xFF));

    // La fréquence obtenue diffère de celle demandée à cause de l'arrondi entier :
    // c'est elle qui fait foi pour convertir des ticks en millisecondes.
    return BASE_FREQUENCY / divisor;
}

} /* namespace x86_64::PIT */
