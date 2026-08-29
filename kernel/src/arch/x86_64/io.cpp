#include "hal/io.hpp"

namespace HAL::IO {

std::uint8_t PortIn8(std::uint16_t port) {
    std::uint8_t value;
    asm volatile("inb %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

std::uint16_t PortIn16(std::uint16_t port) {
    std::uint16_t value;
    asm volatile("inw %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

std::uint32_t PortIn32(std::uint16_t port) {
    std::uint32_t value;
    asm volatile("inl %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

void PortOut8(std::uint16_t port, std::uint8_t value) {
    asm volatile("outb %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

void PortOut16(std::uint16_t port, std::uint16_t value) {
    asm volatile("outw %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

void PortOut32(std::uint16_t port, std::uint32_t value) {
    asm volatile("outl %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

void PortWait(void) {
    // Le port 0x80 est utilisé par le POST du BIOS et n'est câblé sur rien après
    // le démarrage : une écriture dessus coûte un cycle de bus ISA complet, ce
    // qui suffit à laisser respirer les vieux contrôleurs (PIC, PS/2, CMOS).
    asm volatile("outb %%al, $0x80" : : "a"(static_cast<std::uint8_t>(0)) : "memory");
}

bool HasPortIo(void) {
    return true;
}

// ----------------------------------------------------------------------------
// MMIO : sur x86_64 le cache est cohérent et les accès `volatile` suffisent ;
// seule une barrière explicite est nécessaire pour ordonner lectures et
// écritures vis-à-vis des périphériques.
// ----------------------------------------------------------------------------

std::uint8_t MmioRead8(VirtAddr address) {
    return *reinterpret_cast<volatile std::uint8_t*>(address);
}

std::uint16_t MmioRead16(VirtAddr address) {
    return *reinterpret_cast<volatile std::uint16_t*>(address);
}

std::uint32_t MmioRead32(VirtAddr address) {
    return *reinterpret_cast<volatile std::uint32_t*>(address);
}

std::uint64_t MmioRead64(VirtAddr address) {
    return *reinterpret_cast<volatile std::uint64_t*>(address);
}

void MmioWrite8(VirtAddr address, std::uint8_t value) {
    *reinterpret_cast<volatile std::uint8_t*>(address) = value;
}

void MmioWrite16(VirtAddr address, std::uint16_t value) {
    *reinterpret_cast<volatile std::uint16_t*>(address) = value;
}

void MmioWrite32(VirtAddr address, std::uint32_t value) {
    *reinterpret_cast<volatile std::uint32_t*>(address) = value;
}

void MmioWrite64(VirtAddr address, std::uint64_t value) {
    *reinterpret_cast<volatile std::uint64_t*>(address) = value;
}

void Barrier(void) {
    asm volatile("mfence" : : : "memory");
}

} /* namespace HAL::IO */
