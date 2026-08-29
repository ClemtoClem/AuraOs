#pragma once

/**
 * @brief Disposition du bloc de registres sauvegardé par boot/vectors.S.
 *
 * Toute modification ici doit être répercutée sur les constantes FRAME_* de
 * vectors.S : les deux descriptions doivent rester rigoureusement identiques.
 */

#include <cstdint>

namespace aarch64 {

    /// Index des 16 entrées de la table des vecteurs, tel que stocké par vectors.S.
    enum class ExceptionKind : std::uint64_t {
        CurrentSp0Synchronous = 0,
        CurrentSp0Irq,
        CurrentSp0Fiq,
        CurrentSp0SError,

        CurrentSpxSynchronous,
        CurrentSpxIrq,
        CurrentSpxFiq,
        CurrentSpxSError,

        LowerA64Synchronous,
        LowerA64Irq,
        LowerA64Fiq,
        LowerA64SError,

        LowerA32Synchronous,
        LowerA32Irq,
        LowerA32Fiq,
        LowerA32SError,
    };

    /**
     * @brief Base des numéros de vecteur attribués aux exceptions synchrones.
     *
     * La table de gestionnaires de HAL::Interrupt est indexée par INTID du GIC ;
     * les classes d'exception ESR_EL1 (0..0x3F) partageraient donc les mêmes
     * index que les SGI et PPI. On les décale au-delà des INTID réellement
     * utilisés par la plateforme (SPI 32..63 sur la machine `virt`) : un
     * gestionnaire d'appel système s'enregistre ainsi sur
     * EXCEPTION_VECTOR_BASE + EC_SVC_A64.
     */
    constexpr std::uint32_t EXCEPTION_VECTOR_BASE = 192;

    struct [[gnu::packed]] Registers {
        std::uint64_t x[31];       ///< x0..x30 (x30 = LR), offsets 0x00..0xF0
        std::uint64_t sp;          ///< 0xF8 — pile interrompue
        std::uint64_t elr;         ///< 0x100 — ELR_EL1, adresse de reprise
        std::uint64_t spsr;        ///< 0x108 — SPSR_EL1, PSTATE sauvegardé
        std::uint64_t esr;         ///< 0x110 — ESR_EL1, cause de l'exception
        std::uint64_t far;         ///< 0x118 — FAR_EL1, adresse fautive
        std::uint64_t kind;        ///< 0x120 — index dans la table des vecteurs
        std::uint64_t reserved;    ///< 0x128 — alignement de la pile sur 16 octets
    };

    static_assert(sizeof(Registers) == 0x130,
                  "La taille du bloc de registres doit correspondre a FRAME_SIZE");

} // namespace aarch64

/// Répartiteur appelé par chacun des 16 gestionnaires de vectors.S.
extern "C" void aarch64_ExceptionDispatch(aarch64::Registers* registers);
