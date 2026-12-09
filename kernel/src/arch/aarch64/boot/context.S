// ============================================================================
// context.S — Commutation de contexte matériel AArch64
//
// L'AAPCS64 garantit que x19..x28, x29 (FP) et x30 (LR) survivent à un appel de
// fonction : ce sont donc les seuls registres qu'un changement de contexte
// coopératif doit sauvegarder. Le bloc fait 96 octets, multiple de 16 comme
// l'exige l'alignement de pile de l'architecture.
// ============================================================================

#define CONTEXT_SIZE 96
#define FPU_OFFSET   16
#define FPCR_OFFSET  528
#define FPSR_OFFSET  536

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

    // Etat FP/SIMD : q0..q31, FPCR, FPSR.
    stp     q0,  q1,  [x0, #FPU_OFFSET + 0]
    stp     q2,  q3,  [x0, #FPU_OFFSET + 32]
    stp     q4,  q5,  [x0, #FPU_OFFSET + 64]
    stp     q6,  q7,  [x0, #FPU_OFFSET + 96]
    stp     q8,  q9,  [x0, #FPU_OFFSET + 128]
    stp     q10, q11, [x0, #FPU_OFFSET + 160]
    stp     q12, q13, [x0, #FPU_OFFSET + 192]
    stp     q14, q15, [x0, #FPU_OFFSET + 224]
    stp     q16, q17, [x0, #FPU_OFFSET + 256]
    stp     q18, q19, [x0, #FPU_OFFSET + 288]
    stp     q20, q21, [x0, #FPU_OFFSET + 320]
    stp     q22, q23, [x0, #FPU_OFFSET + 352]
    stp     q24, q25, [x0, #FPU_OFFSET + 384]
    stp     q26, q27, [x0, #FPU_OFFSET + 416]
    stp     q28, q29, [x0, #FPU_OFFSET + 448]
    stp     q30, q31, [x0, #FPU_OFFSET + 480]
    mrs     x2, fpcr
    str     x2, [x0, #FPCR_OFFSET]
    mrs     x2, fpsr
    str     x2, [x0, #FPSR_OFFSET]

    mov     x2, sp
    str     x2, [x0]                // from->stack_pointer = SP courant
    ldr     x2, [x1]                // SP = to->stack_pointer
    mov     sp, x2

    ldr     x2, [x1, #FPCR_OFFSET]
    msr     fpcr, x2
    ldr     x2, [x1, #FPSR_OFFSET]
    msr     fpsr, x2
    ldp     q0,  q1,  [x1, #FPU_OFFSET + 0]
    ldp     q2,  q3,  [x1, #FPU_OFFSET + 32]
    ldp     q4,  q5,  [x1, #FPU_OFFSET + 64]
    ldp     q6,  q7,  [x1, #FPU_OFFSET + 96]
    ldp     q8,  q9,  [x1, #FPU_OFFSET + 128]
    ldp     q10, q11, [x1, #FPU_OFFSET + 160]
    ldp     q12, q13, [x1, #FPU_OFFSET + 192]
    ldp     q14, q15, [x1, #FPU_OFFSET + 224]
    ldp     q16, q17, [x1, #FPU_OFFSET + 256]
    ldp     q18, q19, [x1, #FPU_OFFSET + 288]
    ldp     q20, q21, [x1, #FPU_OFFSET + 320]
    ldp     q22, q23, [x1, #FPU_OFFSET + 352]
    ldp     q24, q25, [x1, #FPU_OFFSET + 384]
    ldp     q26, q27, [x1, #FPU_OFFSET + 416]
    ldp     q28, q29, [x1, #FPU_OFFSET + 448]
    ldp     q30, q31, [x1, #FPU_OFFSET + 480]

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

    ldr     x2, [x0, #FPCR_OFFSET]
    msr     fpcr, x2
    ldr     x2, [x0, #FPSR_OFFSET]
    msr     fpsr, x2
    ldp     q0,  q1,  [x0, #FPU_OFFSET + 0]
    ldp     q2,  q3,  [x0, #FPU_OFFSET + 32]
    ldp     q4,  q5,  [x0, #FPU_OFFSET + 64]
    ldp     q6,  q7,  [x0, #FPU_OFFSET + 96]
    ldp     q8,  q9,  [x0, #FPU_OFFSET + 128]
    ldp     q10, q11, [x0, #FPU_OFFSET + 160]
    ldp     q12, q13, [x0, #FPU_OFFSET + 192]
    ldp     q14, q15, [x0, #FPU_OFFSET + 224]
    ldp     q16, q17, [x0, #FPU_OFFSET + 256]
    ldp     q18, q19, [x0, #FPU_OFFSET + 288]
    ldp     q20, q21, [x0, #FPU_OFFSET + 320]
    ldp     q22, q23, [x0, #FPU_OFFSET + 352]
    ldp     q24, q25, [x0, #FPU_OFFSET + 384]
    ldp     q26, q27, [x0, #FPU_OFFSET + 416]
    ldp     q28, q29, [x0, #FPU_OFFSET + 448]
    ldp     q30, q31, [x0, #FPU_OFFSET + 480]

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
