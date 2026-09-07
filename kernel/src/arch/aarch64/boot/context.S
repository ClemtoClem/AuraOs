// ============================================================================
// context.S — Commutation de contexte matériel AArch64
//
// L'AAPCS64 garantit que x19..x28, x29 (FP) et x30 (LR) survivent à un appel de
// fonction : ce sont donc les seuls registres qu'un changement de contexte
// coopératif doit sauvegarder. Le bloc fait 96 octets, multiple de 16 comme
// l'exige l'alignement de pile de l'architecture.
// ============================================================================

#define CONTEXT_SIZE 96

    .section .text, "ax"

// void SwitchContext(Context* from /* x0 */, Context* to /* x1 */)
    .global SwitchContext
    .type   SwitchContext, %function
SwitchContext:
    sub     sp, sp, #CONTEXT_SIZE
    stp     x19, x20, [sp, #0x00]
    stp     x21, x22, [sp, #0x10]
    stp     x23, x24, [sp, #0x20]
    stp     x25, x26, [sp, #0x30]
    stp     x27, x28, [sp, #0x40]
    stp     x29, x30, [sp, #0x50]

    mov     x2, sp
    str     x2, [x0]                // from->stack_pointer = SP courant
    ldr     x2, [x1]                // SP = to->stack_pointer
    mov     sp, x2

    ldp     x19, x20, [sp, #0x00]
    ldp     x21, x22, [sp, #0x10]
    ldp     x23, x24, [sp, #0x20]
    ldp     x25, x26, [sp, #0x30]
    ldp     x27, x28, [sp, #0x40]
    ldp     x29, x30, [sp, #0x50]
    add     sp, sp, #CONTEXT_SIZE
    ret                             // Reprend à l'adresse de retour du fil cible
    .size SwitchContext, . - SwitchContext

// [[noreturn]] void StartContext(Context* to /* x0 */)
    .global StartContext
    .type   StartContext, %function
StartContext:
    ldr     x2, [x0]
    mov     sp, x2

    ldp     x19, x20, [sp, #0x00]
    ldp     x21, x22, [sp, #0x10]
    ldp     x23, x24, [sp, #0x20]
    ldp     x25, x26, [sp, #0x30]
    ldp     x27, x28, [sp, #0x40]
    ldp     x29, x30, [sp, #0x50]
    add     sp, sp, #CONTEXT_SIZE
    ret
    .size StartContext, . - StartContext

// Adresse de retour placée par CreateContext au sommet d'une pile neuve.
// x19 contient le point d'entrée du fil et x20 son argument.
    .global ThreadTrampoline
    .type   ThreadTrampoline, %function
ThreadTrampoline:
    // Un fil neuf démarre les interruptions ouvertes, quelle que soit l'origine
    // du basculement. Sans cela, un fil élu depuis le répartiteur d'interruption
    // — donc DAIF.I armé — s'exécuterait masqué et ne pourrait jamais être
    // préempté : une boucle sans point de cession y figerait le cœur.
    msr     daifclr, #3             // Démasque IRQ (bit 1) et FIQ (bit 0)

    mov     x0, x20                 // Argument 1 : argument du fil
    blr     x19                     // entry(argument)
    bl      HalThreadExit           // Ne revient jamais
    brk     #0                      // Filet de sécurité
    .size ThreadTrampoline, . - ThreadTrampoline
