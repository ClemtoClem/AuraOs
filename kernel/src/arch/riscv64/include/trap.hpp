#pragma once

/**
 * @brief Disposition du bloc de registres sauvegardé par boot/trap.S.
 *
 * Toute modification ici doit être répercutée sur les constantes FRAME_* de
 * trap.S : les deux descriptions doivent rester rigoureusement identiques.
 */

#include <cstdint>

namespace riscv64 {

    struct [[gnu::packed]] Registers {
        /// x1..x31 : x0 est câblé à zéro et n'a rien à sauvegarder.
        /// x[0] = ra, x[1] = sp, x[7] = s0, x[9] = a0, ...
        std::uint64_t x[31];

        std::uint64_t sepc;      ///< 0xF8  — adresse de reprise
        std::uint64_t sstatus;   ///< 0x100 — état du mode superviseur
        std::uint64_t scause;    ///< 0x108 — cause de la trappe
        std::uint64_t stval;     ///< 0x110 — adresse ou instruction fautive
        std::uint64_t reserved;  ///< 0x118 — alignement de la pile sur 16 octets
    };

    static_assert(sizeof(Registers) == 0x120,
                  "La taille du bloc de registres doit correspondre a FRAME_SIZE");

    /// Indices pratiques dans Registers::x (numéro du registre moins un).
    constexpr std::size_t REG_RA = 0;
    constexpr std::size_t REG_SP = 1;
    constexpr std::size_t REG_A0 = 9;

    /**
     * @brief Base des numéros de vecteur attribués aux causes locales.
     *
     * La table de gestionnaires de HAL::Interrupt est indexée par source PLIC ;
     * les causes locales (minuterie, logicielle, externe) n'y ont pas de numéro
     * naturel et sont décalées au-delà des sources réellement câblées.
     */
    constexpr std::uint32_t LOCAL_VECTOR_BASE = 128;

    /// Base des numéros de vecteur attribués aux exceptions synchrones.
    constexpr std::uint32_t EXCEPTION_VECTOR_BASE = 192;

} // namespace riscv64

/// Répartiteur appelé par trap_entry ; défini dans interrupt.cpp.
extern "C" void riscv64_TrapDispatch(riscv64::Registers* registers);

/// Identifiant du hart d'amorçage, renseigné par boot.S.
extern "C" std::uint64_t riscv64_boot_hart;
