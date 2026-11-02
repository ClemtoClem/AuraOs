/**
 * @file io_2.cpp
 * @brief Gestion des entrées/sorties et accès mémoire (MMIO) pour ARM.
 */
#include "hal/io.hpp"

namespace HAL::IO {

// ----------------------------------------------------------------------------
// AArch64 ne possède pas d'espace d'adressage d'E/S séparé : tout périphérique
// est vu par MMIO. Les fonctions Port* n'ont donc pas d'équivalent matériel et
// sont volontairement inertes plutôt qu'absentes, pour que le code portable
// puisse tester HasPortIo() au lieu d'être conditionné à la compilation.
// ----------------------------------------------------------------------------

std::uint8_t PortIn8(std::uint16_t)   { return 0xFF; }
std::uint16_t PortIn16(std::uint16_t) { return 0xFFFF; }
std::uint32_t PortIn32(std::uint16_t) { return 0xFFFF'FFFF; }

void PortOut8(std::uint16_t, std::uint8_t)   {}
void PortOut16(std::uint16_t, std::uint16_t) {}
void PortOut32(std::uint16_t, std::uint32_t) {}

void PortWait(void) {}

bool HasPortIo(void) {
    return false;
}

// ----------------------------------------------------------------------------
// MMIO. Sur ARM, le processeur réordonne librement les accès mémoire : chaque
// lecture est suivie d'une barrière et chaque écriture en est précédée, de
// façon qu'une séquence de registres soit vue dans l'ordre par le périphérique.
// ----------------------------------------------------------------------------

namespace {

    /// Data Memory Barrier, portée « système », lectures et écritures.
    inline void DataBarrier() {
        asm volatile("dmb sy" : : : "memory");
    }

} /* namespace */

std::uint8_t MmioRead8(VirtAddr address) {
    const auto value = *reinterpret_cast<volatile std::uint8_t*>(address);
    DataBarrier();
    return value;
}

std::uint16_t MmioRead16(VirtAddr address) {
    const auto value = *reinterpret_cast<volatile std::uint16_t*>(address);
    DataBarrier();
    return value;
}

std::uint32_t MmioRead32(VirtAddr address) {
    const auto value = *reinterpret_cast<volatile std::uint32_t*>(address);
    DataBarrier();
    return value;
}

std::uint64_t MmioRead64(VirtAddr address) {
    const auto value = *reinterpret_cast<volatile std::uint64_t*>(address);
    DataBarrier();
    return value;
}

void MmioWrite8(VirtAddr address, std::uint8_t value) {
    DataBarrier();
    *reinterpret_cast<volatile std::uint8_t*>(address) = value;
}

void MmioWrite16(VirtAddr address, std::uint16_t value) {
    DataBarrier();
    *reinterpret_cast<volatile std::uint16_t*>(address) = value;
}

void MmioWrite32(VirtAddr address, std::uint32_t value) {
    DataBarrier();
    *reinterpret_cast<volatile std::uint32_t*>(address) = value;
}

void MmioWrite64(VirtAddr address, std::uint64_t value) {
    DataBarrier();
    *reinterpret_cast<volatile std::uint64_t*>(address) = value;
}

void Barrier(void) {
    // DSB attend la *fin* effective des accès, là où DMB n'en ordonne que la
    // visibilité : c'est ce qu'il faut avant de rendre la main au matériel.
    asm volatile("dsb sy" : : : "memory");
    asm volatile("isb");
}

} /* namespace HAL::IO */