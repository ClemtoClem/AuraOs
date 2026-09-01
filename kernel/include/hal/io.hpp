#pragma once

/**
 * @brief Abstraction des acces peripheriques.
 *
 * Le x86 dispose d'un espace d'adressage d'E/S separe (instructions `in`/`out`),
 * la ou ARM ne connait que le Memory-Mapped I/O. La HAL expose les deux familles :
 * `Port*` n'à de sens que sur les architectures qui possedent un espace d'E/S
 * dedie (l'implementation AArch64 les redirige vers la fenetre PCI ou les rend
 * inertes), tandis que `Mmio*` fonctionne partout.
 */

#include "types.hpp"

namespace HAL::IO {

    // ====================================================
    // ESPACE D'ADRESSAGE D'E/S (x86)
    // ====================================================

    std::uint8_t  PortIn8(std::uint16_t port);
    std::uint16_t PortIn16(std::uint16_t port);
    std::uint32_t PortIn32(std::uint16_t port);

    void PortOut8(std::uint16_t port, std::uint8_t value);
    void PortOut16(std::uint16_t port, std::uint16_t value);
    void PortOut32(std::uint16_t port, std::uint32_t value);

    /**
     * @brief Petite temporisation d'E/S (necessaire pour les peripheriques ISA lents).
     */
    void PortWait(void);

    /**
     * @brief Indique si l'architecture possede un espace d'E/S dedie.
     */
    bool HasPortIo(void);

    // ====================================================
    // MEMORY-MAPPED I/O
    // ====================================================

    std::uint8_t  MmioRead8(VirtAddr address);
    std::uint16_t MmioRead16(VirtAddr address);
    std::uint32_t MmioRead32(VirtAddr address);
    std::uint64_t MmioRead64(VirtAddr address);

    void MmioWrite8(VirtAddr address, std::uint8_t value);
    void MmioWrite16(VirtAddr address, std::uint16_t value);
    void MmioWrite32(VirtAddr address, std::uint32_t value);
    void MmioWrite64(VirtAddr address, std::uint64_t value);

    /**
     * @brief Barriere memoire complete : garantit que toutes les ecritures MMIO
     *        precedentes sont visibles du peripherique avant les suivantes.
     */
    void Barrier(void);

} /* namespace HAL::IO */
