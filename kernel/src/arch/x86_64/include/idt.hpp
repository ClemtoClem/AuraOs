#pragma once

/**
 * @brief Interrupt Descriptor Table et disposition mémoire de la pile d'interruption.
 */

#include <cstdint>

namespace x86_64 {

    /**
     * @brief État complet sauvegardé par isr.asm, du champ le plus bas en mémoire
     *        au plus haut. L'ordre reflète exactement la séquence de `push` du
     *        stub commun, puis ce que le processeur a lui-même empilé.
     */
    struct [[gnu::packed]] Registers {
        // Empilés par isr_common (r15 en dernier, donc à l'adresse la plus basse)
        std::uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
        std::uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;

        // Empilés par le stub du vecteur
        std::uint64_t vector;
        std::uint64_t error_code;

        // Empilés par le processeur lors de l'entrée en interruption
        std::uint64_t rip;
        std::uint64_t cs;
        std::uint64_t rflags;
        std::uint64_t rsp;
        std::uint64_t ss;
    };

    namespace IDT {

        /**
         * @brief Remplir les 256 portes d'interruption et charger l'IDTR.
         */
        bool Init(void);

    /// Charge l'IDTR du cœur courant sur la table deja batie par Init.
    void Load(void);

    } // namespace IDT

} // namespace x86_64

/// Table des 256 stubs générés par isr.asm.
extern "C" const std::uint64_t isr_stub_table[256];

/// Répartiteur appelé par isr_common ; défini dans interrupt.cpp.
extern "C" void x86_64_InterruptDispatch(x86_64::Registers* registers);
