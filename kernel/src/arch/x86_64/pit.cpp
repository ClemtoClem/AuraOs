#include "pit.hpp"

#include "hal/io.hpp"

namespace x86_64::PIT {

namespace {

    constexpr std::uint16_t CHANNEL0_DATA = 0x40;
    constexpr std::uint16_t COMMAND       = 0x43;

    /**
     * @brief Mot de commande : canal 0, octet bas puis haut, **mode 2**, binaire.
     *
     * Mode 2 — générateur de fréquence — et non mode 3 — onde carrée. La
     * différence est invisible derrière le PIC et fausse tout derrière l'IO-APIC.
     *
     * En mode 3, la sortie du compteur est un créneau : elle monte au début de la
     * période et redescend à la moitié, soit **deux transitions par période**. Le
     * 8259A n'en retenait qu'une ; l'entrée de l'IO-APIC les voit toutes les deux
     * et délivre deux interruptions. L'horloge murale avançait alors exactement
     * deux fois trop vite — `SleepMs(50)` ne durait que vingt-cinq millisecondes.
     *
     * Rien ne le disait : le tick restait régulier, l'ordonnanceur tournait, et
     * seul le compteur libre du HPET, lu en parallèle, a permis de le voir.
     *
     * En mode 2, la sortie ne descend que le temps d'une impulsion, à la fin du
     * décompte : une transition, une interruption, quel que soit le contrôleur.
     */
    constexpr std::uint8_t COMMAND_WORD = 0x34;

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
