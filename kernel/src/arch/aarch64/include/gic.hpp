#pragma once

/**
 * @brief Pilote du Generic Interrupt Controller v2.
 *
 * Le GIC se compose de deux blocs : le *distributeur* (GICD), global, qui
 * décide quelles sources sont actives et vers quel cœur elles partent, et
 * l'*interface CPU* (GICC), locale à chaque cœur, par laquelle on acquitte les
 * interruptions.
 *
 * Les INTID sont répartis en trois familles :
 *   0..15   SGI  — interruptions logicielles entre cœurs
 *   16..31  PPI  — périphériques privés au cœur (dont le Generic Timer)
 *   32..    SPI  — périphériques partagés
 */

#include <cstdint>

#include "hal/types.hpp"

namespace aarch64::GIC {

    /// Adresses de la machine `virt` de QEMU (GICv2).
    constexpr HAL::VirtAddr DISTRIBUTOR_BASE = 0x0800'0000;
    constexpr HAL::VirtAddr CPU_INTERFACE_BASE = 0x0801'0000;

    /// INTID du timer virtuel EL1, câblé en PPI sur toutes les plateformes ARM.
    constexpr std::uint32_t INTID_VIRTUAL_TIMER = 27;
    /// Première SPI (périphériques partagés).
    constexpr std::uint32_t INTID_FIRST_SPI = 32;
    /// Valeur renvoyée par GICC_IAR quand il n'y a rien à traiter.
    constexpr std::uint32_t INTID_SPURIOUS = 1023;

    constexpr std::uint32_t MAX_INTERRUPTS = 1020;

    /**
     * @brief Initialiser le distributeur et l'interface CPU du cœur courant.
     */
    bool Init(void);

    /// Met en service l'interface CPU du cœur courant.
    void InitLocal(void);

    /// Leve une interruption logicielle chez un autre coeur.
    void SendSoftwareInterrupt(std::uint32_t target_index, std::uint32_t sgi_id);

    /// Autoriser / interdire une source d'interruption.
    void Enable(std::uint32_t interrupt_id);
    void Disable(std::uint32_t interrupt_id);

    /**
     * @brief Acquitter l'interruption en attente.
     * @returns L'INTID à traiter, ou INTID_SPURIOUS s'il n'y a rien.
     */
    std::uint32_t Acknowledge(void);

    /**
     * @brief Signaler la fin du traitement de `interrupt_id` (GICC_EOIR).
     */
    void EndOfInterrupt(std::uint32_t interrupt_id);

    /**
     * @brief Fixer la priorité d'une source (0 = la plus urgente).
     */
    void SetPriority(std::uint32_t interrupt_id, std::uint8_t priority);

} // namespace aarch64::GIC
