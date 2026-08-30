#include "hal/io.hpp"

#include "arch/riscv64/arch_registers.hpp"

namespace HAL::IO {

// ----------------------------------------------------------------------------
// Comme ARM, RISC-V ne possède pas d'espace d'adressage d'E/S séparé : tout
// périphérique est vu par MMIO. Les fonctions Port* restent définies mais
// inertes, pour que le code portable puisse interroger HasPortIo() plutôt que
// d'être conditionné à la compilation.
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
// MMIO. Le modèle mémoire RISC-V est faiblement ordonné : `fence` précise quels
// accès doivent être achevés avant quels autres. Le suffixe distingue les accès
// mémoire (r/w) des accès périphériques (i/o).
// ----------------------------------------------------------------------------

namespace {

    /// Ordonne les lectures périphériques déjà émises avant celles qui suivent.
    inline void FenceAfterRead() {
        asm volatile("fence i, ir" : : : "memory");
    }

    /// Garantit que les écritures précédentes sont visibles avant la suivante.
    inline void FenceBeforeWrite() {
        asm volatile("fence w, o" : : : "memory");
    }

} /* namespace */

std::uint8_t MmioRead8(VirtAddr address) {
    const auto value = *reinterpret_cast<volatile std::uint8_t*>(address);
    FenceAfterRead();
    return value;
}

std::uint16_t MmioRead16(VirtAddr address) {
    const auto value = *reinterpret_cast<volatile std::uint16_t*>(address);
    FenceAfterRead();
    return value;
}

std::uint32_t MmioRead32(VirtAddr address) {
    const auto value = *reinterpret_cast<volatile std::uint32_t*>(address);
    FenceAfterRead();
    return value;
}

std::uint64_t MmioRead64(VirtAddr address) {
    const auto value = *reinterpret_cast<volatile std::uint64_t*>(address);
    FenceAfterRead();
    return value;
}

void MmioWrite8(VirtAddr address, std::uint8_t value) {
    FenceBeforeWrite();
    *reinterpret_cast<volatile std::uint8_t*>(address) = value;
}

void MmioWrite16(VirtAddr address, std::uint16_t value) {
    FenceBeforeWrite();
    *reinterpret_cast<volatile std::uint16_t*>(address) = value;
}

void MmioWrite32(VirtAddr address, std::uint32_t value) {
    FenceBeforeWrite();
    *reinterpret_cast<volatile std::uint32_t*>(address) = value;
}

void MmioWrite64(VirtAddr address, std::uint64_t value) {
    FenceBeforeWrite();
    *reinterpret_cast<volatile std::uint64_t*>(address) = value;
}

void Barrier(void) {
    riscv64::MemoryFence();
}

} /* namespace HAL::IO */
