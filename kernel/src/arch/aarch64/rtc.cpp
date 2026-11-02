#include "hal/rtc.hpp"

#include "hal/io.hpp"

namespace HAL::Rtc {

namespace {

    /**
     * @brief PL031 de la machine `virt` de QEMU.
     *
     * Bien plus simple que le MC146818 du x86 : un unique registre de trente-deux
     * bits portant les secondes écoulées depuis l'époque. Ni BCD, ni découpage en
     * champs, ni fenêtre de mise à jour à éviter — la lecture est atomique par
     * construction.
     *
     * L'adresse est sous `DEVICE_LIMIT` : elle tombe dans la fenêtre que l'espace
     * du noyau projette à l'identique, et ne demande donc aucune projection
     * explicite.
     */
    constexpr HAL::VirtAddr BASE = 0x0901'0000;

    /// Valeur courante, en secondes depuis le 1er janvier 1970.
    constexpr HAL::VirtAddr REG_DR = BASE + 0x00;
    
    /// Identification : les quatre octets de poids faible valent 0x31, 0x10, 0x14, 0x00.
    constexpr HAL::VirtAddr REG_PERIPH_ID0 = BASE + 0xFE0;

    bool g_available = false;

} /* namespace */

bool Init(void) {
    // Le PL031 se nomme : son premier registre d'identification vaut 0x31. Le
    // vérifier évite de prendre pour une date ce qu'un bus non câblé rendrait.
    g_available = (HAL::IO::MmioRead32(REG_PERIPH_ID0) & 0xFF) == 0x31;
    return g_available;
}

bool IsAvailable(void) {
    return g_available;
}

const char* Name(void) {
    return g_available ? "PL031" : "aucun";
}

bool Read(DateTime& out) {
    if (!g_available) {
        return false;
    }

    out = FromUnixTime(HAL::IO::MmioRead32(REG_DR));
    return out.IsValid();
}

} /* namespace HAL::Rtc */