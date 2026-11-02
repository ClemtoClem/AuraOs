#pragma once

/**
 * @brief Pilote du couple de PIC 8259A (maître + esclave).
 *
 * Au démarrage, les IRQ matérielles 0..15 sont câblées sur les vecteurs 8..15
 * et 0x70..0x77, qui entrent en collision avec les exceptions du processeur en
 * mode protégé. Le remappage est donc obligatoire avant toute activation des
 * interruptions.
 */

#include <cstdint>

namespace x86_64::PIC {

    /// Premier vecteur attribué aux IRQ du PIC maître (IRQ 0 -> vecteur 32).
    constexpr std::uint8_t VECTOR_BASE = 32;
    /// Nombre de lignes matérielles gérées par le couple de PIC.
    constexpr std::uint8_t IRQ_COUNT   = 16;

    /**
     * @brief Remapper les deux PIC puis masquer toutes les lignes.
     */
    void Init(void);

    /// Masquer / démasquer une ligne matérielle (0..15).
    void Mask(std::uint8_t irq);
    void Unmask(std::uint8_t irq);

    /**
     * @brief Signaler la fin d'interruption (EOI) au(x) PIC concerné(s).
     */
    void EndOfInterrupt(std::uint8_t irq);

    /**
     * @brief Détecter une interruption fantôme (spurious) sur l'IRQ 7 ou 15.
     * @returns `true` si l'interruption doit être ignorée sans EOI complet.
     */
    bool IsSpurious(std::uint8_t irq);

    /**
     * @brief Masquer définitivement le PIC (préalable au passage à l'APIC).
     */
    void Disable(void);

} // namespace x86_64::PIC
