// ============================================================================
// context.S — Commutation de contexte matériel RISC-V 64 bits
//
// L'ABI RISC-V garantit que ra et s0..s11 survivent à un appel de fonction :
// ce sont donc les seuls registres qu'un changement de contexte coopératif
// doit sauvegarder. 13 registres, arrondis à 112 octets pour respecter
// l'alignement de pile sur 16 octets.
// ============================================================================

#define CONTEXT_SIZE 112

#define OFF_RA  0
#define OFF_S0  8
#define OFF_S1  16
// s2..s11 suivent, de 24 à 96.

    .section .text, "ax"

// void SwitchContext(Context* from /* a0 */, Context* to /* a1 */)
    .global SwitchContext
    .type   SwitchContext, @function
SwitchContext:
    addi    sp, sp, -CONTEXT_SIZE
    sd      ra,  OFF_RA(sp)
    sd      s0,  OFF_S0(sp)
    sd      s1,  OFF_S1(sp)
    sd      s2,  24(sp)
    sd      s3,  32(sp)
    sd      s4,  40(sp)
    sd      s5,  48(sp)
    sd      s6,  56(sp)
    sd      s7,  64(sp)
    sd      s8,  72(sp)
    sd      s9,  80(sp)
    sd      s10, 88(sp)
    sd      s11, 96(sp)

    sd      sp, 0(a0)                   // from->stack_pointer = sp courant
    ld      sp, 0(a1)                   // sp = to->stack_pointer

    ld      ra,  OFF_RA(sp)
    ld      s0,  OFF_S0(sp)
    ld      s1,  OFF_S1(sp)
    ld      s2,  24(sp)
    ld      s3,  32(sp)
    ld      s4,  40(sp)
    ld      s5,  48(sp)
    ld      s6,  56(sp)
    ld      s7,  64(sp)
    ld      s8,  72(sp)
    ld      s9,  80(sp)
    ld      s10, 88(sp)
    ld      s11, 96(sp)
    addi    sp, sp, CONTEXT_SIZE
    ret                                 // Reprend à l'adresse de retour du fil cible
    .size SwitchContext, . - SwitchContext

// [[noreturn]] void StartContext(Context* to /* a0 */)
    .global StartContext
    .type   StartContext, @function
StartContext:
    ld      sp, 0(a0)

    ld      ra,  OFF_RA(sp)
    ld      s0,  OFF_S0(sp)
    ld      s1,  OFF_S1(sp)
    ld      s2,  24(sp)
    ld      s3,  32(sp)
    ld      s4,  40(sp)
    ld      s5,  48(sp)
    ld      s6,  56(sp)
    ld      s7,  64(sp)
    ld      s8,  72(sp)
    ld      s9,  80(sp)
    ld      s10, 88(sp)
    ld      s11, 96(sp)
    addi    sp, sp, CONTEXT_SIZE
    ret
    .size StartContext, . - StartContext

// Adresse de retour placée par CreateContext au sommet d'une pile neuve.
// s0 contient le point d'entrée du fil et s1 son argument.
    .global ThreadTrampoline
    .type   ThreadTrampoline, @function
ThreadTrampoline:
    // Un fil neuf démarre les interruptions ouvertes, quelle que soit l'origine
    // du basculement. Sans cela, un fil élu depuis le répartiteur de trappe —
    // donc sstatus.SIE effacé — s'exécuterait masqué et ne pourrait jamais être
    // préempté : une boucle sans point de cession y figerait le hart.
    csrsi   sstatus, 2                  // sstatus.SIE = 1

    mv      a0, s1                      // Argument 1 : argument du fil
    jalr    s0                          // entry(argument)
    call    HalThreadExit               // Ne revient jamais
    unimp                               // Filet de sécurité
    .size ThreadTrampoline, . - ThreadTrampoline
