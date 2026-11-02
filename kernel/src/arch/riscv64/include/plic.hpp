#pragma once

/**
 * @brief Platform-Level Interrupt Controller.
 *
 * Le PLIC est à RISC-V ce que le PIC est au x86 et le GIC à ARM : il collecte
 * les lignes des périphériques et les présente au cœur sous la forme d'une
 * unique interruption externe (cause 9). Le noyau doit ensuite « réclamer »
 * la source auprès du PLIC pour savoir laquelle a déclenché.
 *
 * Le PLIC raisonne en *contextes* : un couple (hart, mode de privilège). Sur la
 * machine `virt` de QEMU, le contexte 2*hart correspond au mode machine et
 * 2*hart + 1 au mode superviseur — c'est ce dernier qui nous concerne.
 */

#include <cstdint>

#include "hal/types.hpp"

namespace riscv64::PLIC {

    /// Adresse du PLIC sur la machine `virt` de QEMU.
    constexpr HAL::VirtAddr BASE = 0x0C00'0000;

    /// La source 0 n'existe pas : elle signifie « aucune interruption ».
    constexpr std::uint32_t SOURCE_NONE = 0;
    constexpr std::uint32_t MAX_SOURCES = 128;

    /// Ligne du premier UART 16550 sur la machine `virt`.
    constexpr std::uint32_t SOURCE_UART0 = 10;

    /**
     * @brief Initialiser le contexte superviseur du hart courant.
     */
    bool Init(std::uint64_t hart);

    /// Autoriser / interdire une source pour le contexte courant.
    void Enable(std::uint32_t source);
    void Disable(std::uint32_t source);

    /**
     * @brief Réclamer la source en attente.
     * @returns Le numéro de source, ou SOURCE_NONE s'il n'y a rien.
     */
    std::uint32_t Claim(void);

    /**
     * @brief Signaler au PLIC que la source est traitée.
     */
    void Complete(std::uint32_t source);

    /**
     * @brief Fixer la priorité d'une source. La valeur 0 désactive la source :
     *        toute source utile doit donc recevoir une priorité non nulle.
     */
    void SetPriority(std::uint32_t source, std::uint32_t priority);

} // namespace riscv64::PLIC
