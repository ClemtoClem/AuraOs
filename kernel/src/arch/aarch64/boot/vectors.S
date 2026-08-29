// ============================================================================
// vectors.S — Table des vecteurs d'exception EL1 (VBAR_EL1)
//
// ARM n'a pas d'équivalent de l'IDT : VBAR_EL1 pointe sur une table de 16
// entrées de 128 octets chacune, dont la position détermine à elle seule la
// nature de l'exception. Chaque entrée n'a donc la place que d'un saut vers le
// vrai gestionnaire.
//
//   Offset  Origine de l'exception
//   0x000   EL courant, pile SP_EL0   : Synchrone / IRQ / FIQ / SError
//   0x200   EL courant, pile SP_ELx   : Synchrone / IRQ / FIQ / SError
//   0x400   EL inférieur en AArch64   : Synchrone / IRQ / FIQ / SError
//   0x600   EL inférieur en AArch32   : Synchrone / IRQ / FIQ / SError
// ============================================================================

// Taille du bloc de registres sauvegardé : doit rester synchronisée avec
// aarch64::Registers (voir include/exceptions.hpp).
#define FRAME_SIZE      0x130

#define FRAME_X30       0xF0
#define FRAME_SP        0xF8
#define FRAME_ELR       0x100
#define FRAME_SPSR      0x108
#define FRAME_ESR       0x110
#define FRAME_FAR       0x118
#define FRAME_KIND      0x120

    .section .text, "ax"

// ----------------------------------------------------------------------------
// Sauvegarde de l'état interrompu.
// \from_lower : 1 si l'exception vient d'un EL inférieur (la pile interrompue
//               est alors SP_EL0), 0 si elle vient d'EL1 lui-même.
// ----------------------------------------------------------------------------
    .macro SAVE_CONTEXT kind, from_lower
    sub     sp, sp, #FRAME_SIZE

    stp     x0,  x1,  [sp, #0x00]
    stp     x2,  x3,  [sp, #0x10]
    stp     x4,  x5,  [sp, #0x20]
    stp     x6,  x7,  [sp, #0x30]
    stp     x8,  x9,  [sp, #0x40]
    stp     x10, x11, [sp, #0x50]
    stp     x12, x13, [sp, #0x60]
    stp     x14, x15, [sp, #0x70]
    stp     x16, x17, [sp, #0x80]
    stp     x18, x19, [sp, #0x90]
    stp     x20, x21, [sp, #0xA0]
    stp     x22, x23, [sp, #0xB0]
    stp     x24, x25, [sp, #0xC0]
    stp     x26, x27, [sp, #0xD0]
    stp     x28, x29, [sp, #0xE0]
    str     x30,      [sp, #FRAME_X30]

    .if \from_lower
    mrs     x9, sp_el0              // La tâche interrompue utilisait SP_EL0
    .else
    add     x9, sp, #FRAME_SIZE     // La pile d'EL1, telle qu'avant l'exception
    .endif
    str     x9, [sp, #FRAME_SP]

    mrs     x9,  elr_el1            // Adresse de reprise
    mrs     x10, spsr_el1           // PSTATE sauvegardé
    stp     x9, x10, [sp, #FRAME_ELR]

    mrs     x9,  esr_el1            // Cause de l'exception
    mrs     x10, far_el1            // Adresse fautive (accès mémoire)
    stp     x9, x10, [sp, #FRAME_ESR]

    mov     x9, #\kind
    str     x9, [sp, #FRAME_KIND]
    .endm

// ----------------------------------------------------------------------------
// Restauration et reprise.
// ELR/SPSR sont rétablis en premier car x9 et x10 servent de brouillon.
// ----------------------------------------------------------------------------
    .macro RESTORE_CONTEXT
    ldp     x9, x10, [sp, #FRAME_ELR]
    msr     elr_el1,  x9
    msr     spsr_el1, x10

    ldp     x0,  x1,  [sp, #0x00]
    ldp     x2,  x3,  [sp, #0x10]
    ldp     x4,  x5,  [sp, #0x20]
    ldp     x6,  x7,  [sp, #0x30]
    ldp     x8,  x9,  [sp, #0x40]
    ldp     x10, x11, [sp, #0x50]
    ldp     x12, x13, [sp, #0x60]
    ldp     x14, x15, [sp, #0x70]
    ldp     x16, x17, [sp, #0x80]
    ldp     x18, x19, [sp, #0x90]
    ldp     x20, x21, [sp, #0xA0]
    ldp     x22, x23, [sp, #0xB0]
    ldp     x24, x25, [sp, #0xC0]
    ldp     x26, x27, [sp, #0xD0]
    ldp     x28, x29, [sp, #0xE0]
    ldr     x30,      [sp, #FRAME_X30]

    add     sp, sp, #FRAME_SIZE
    eret
    .endm

// ----------------------------------------------------------------------------
// Un gestionnaire complet par entrée de la table.
// ----------------------------------------------------------------------------
    .macro HANDLER name, kind, from_lower
\name:
    SAVE_CONTEXT \kind, \from_lower
    mov     x0, sp                  // Argument 1 : pointeur sur les registres
    bl      aarch64_ExceptionDispatch
    RESTORE_CONTEXT
    .endm

    HANDLER handler_el1_sp0_sync,     0,  0
    HANDLER handler_el1_sp0_irq,      1,  0
    HANDLER handler_el1_sp0_fiq,      2,  0
    HANDLER handler_el1_sp0_serror,   3,  0

    HANDLER handler_el1_spx_sync,     4,  0
    HANDLER handler_el1_spx_irq,      5,  0
    HANDLER handler_el1_spx_fiq,      6,  0
    HANDLER handler_el1_spx_serror,   7,  0

    HANDLER handler_el0_a64_sync,     8,  1
    HANDLER handler_el0_a64_irq,      9,  1
    HANDLER handler_el0_a64_fiq,      10, 1
    HANDLER handler_el0_a64_serror,   11, 1

    HANDLER handler_el0_a32_sync,     12, 1
    HANDLER handler_el0_a32_irq,      13, 1
    HANDLER handler_el0_a32_fiq,      14, 1
    HANDLER handler_el0_a32_serror,   15, 1

// ----------------------------------------------------------------------------
// La table elle-même. VBAR_EL1 impose un alignement sur 2 Kio (bits 0..10 à 0),
// et chaque entrée occupe exactement 128 octets (.align 7).
// ----------------------------------------------------------------------------
    .section .rodata.vectors, "a"
    .align 11
    .global exception_vectors
exception_vectors:
    .align 7
    b       handler_el1_sp0_sync
    .align 7
    b       handler_el1_sp0_irq
    .align 7
    b       handler_el1_sp0_fiq
    .align 7
    b       handler_el1_sp0_serror

    .align 7
    b       handler_el1_spx_sync
    .align 7
    b       handler_el1_spx_irq
    .align 7
    b       handler_el1_spx_fiq
    .align 7
    b       handler_el1_spx_serror

    .align 7
    b       handler_el0_a64_sync
    .align 7
    b       handler_el0_a64_irq
    .align 7
    b       handler_el0_a64_fiq
    .align 7
    b       handler_el0_a64_serror

    .align 7
    b       handler_el0_a32_sync
    .align 7
    b       handler_el0_a32_irq
    .align 7
    b       handler_el0_a32_fiq
    .align 7
    b       handler_el0_a32_serror
