// ============================================================================
// trap.S — Point d'entrée unique des trappes RISC-V (stvec)
//
// RISC-V n'a ni IDT ni table de vecteurs : en mode direct, *toutes* les causes
// — interruptions comme exceptions — arrivent sur la seule adresse inscrite
// dans stvec. C'est le registre scause, lu par le répartiteur C++, qui indique
// ce qui s'est produit.
//
// Le processeur ne sauvegarde rien de lui-même : il se contente de renseigner
// sepc, scause, stval et sstatus. Empiler les 31 registres généraux est donc
// entièrement à notre charge.
// ============================================================================

// Doit rester synchronisé avec riscv64::Registers (include/trap.hpp).
#define FRAME_SIZE      0x120

#define FRAME_SEPC      0xF8
#define FRAME_SSTATUS   0x100
#define FRAME_SCAUSE    0x108
#define FRAME_STVAL     0x110

// Les registres x1..x31 occupent les offsets (n - 1) * 8.
#define REG(n)          (((n) - 1) * 8)

    .section .text, "ax"
    .global trap_entry
    .type   trap_entry, @function
    .align 4                            // stvec exige un alignement sur 4 octets

trap_entry:
    addi    sp, sp, -FRAME_SIZE

    // x1 (ra) puis x5 (t0) en premier : t0 sert ensuite de brouillon pour
    // reconstituer la valeur qu'avait sp avant la trappe.
    sd      x1,  REG(1)(sp)
    sd      x5,  REG(5)(sp)
    addi    t0, sp, FRAME_SIZE
    sd      t0,  REG(2)(sp)             // sp d'origine

    sd      x3,  REG(3)(sp)
    sd      x4,  REG(4)(sp)
    sd      x6,  REG(6)(sp)
    sd      x7,  REG(7)(sp)
    sd      x8,  REG(8)(sp)
    sd      x9,  REG(9)(sp)
    sd      x10, REG(10)(sp)
    sd      x11, REG(11)(sp)
    sd      x12, REG(12)(sp)
    sd      x13, REG(13)(sp)
    sd      x14, REG(14)(sp)
    sd      x15, REG(15)(sp)
    sd      x16, REG(16)(sp)
    sd      x17, REG(17)(sp)
    sd      x18, REG(18)(sp)
    sd      x19, REG(19)(sp)
    sd      x20, REG(20)(sp)
    sd      x21, REG(21)(sp)
    sd      x22, REG(22)(sp)
    sd      x23, REG(23)(sp)
    sd      x24, REG(24)(sp)
    sd      x25, REG(25)(sp)
    sd      x26, REG(26)(sp)
    sd      x27, REG(27)(sp)
    sd      x28, REG(28)(sp)
    sd      x29, REG(29)(sp)
    sd      x30, REG(30)(sp)
    sd      x31, REG(31)(sp)

    // État de la trappe. sepc est sauvegardé puis restauré : le répartiteur peut
    // le modifier, par exemple pour reprendre après l'instruction fautive.
    csrr    t0, sepc
    sd      t0, FRAME_SEPC(sp)
    csrr    t0, sstatus
    sd      t0, FRAME_SSTATUS(sp)
    csrr    t0, scause
    sd      t0, FRAME_SCAUSE(sp)
    csrr    t0, stval
    sd      t0, FRAME_STVAL(sp)

    mv      a0, sp                      // Argument 1 : pointeur sur les registres
    call    riscv64_TrapDispatch

    // Restauration : sepc et sstatus d'abord, tant que t0 est libre.
    ld      t0, FRAME_SEPC(sp)
    csrw    sepc, t0
    ld      t0, FRAME_SSTATUS(sp)
    csrw    sstatus, t0

    ld      x1,  REG(1)(sp)
    ld      x3,  REG(3)(sp)
    ld      x4,  REG(4)(sp)
    ld      x6,  REG(6)(sp)
    ld      x7,  REG(7)(sp)
    ld      x8,  REG(8)(sp)
    ld      x9,  REG(9)(sp)
    ld      x10, REG(10)(sp)
    ld      x11, REG(11)(sp)
    ld      x12, REG(12)(sp)
    ld      x13, REG(13)(sp)
    ld      x14, REG(14)(sp)
    ld      x15, REG(15)(sp)
    ld      x16, REG(16)(sp)
    ld      x17, REG(17)(sp)
    ld      x18, REG(18)(sp)
    ld      x19, REG(19)(sp)
    ld      x20, REG(20)(sp)
    ld      x21, REG(21)(sp)
    ld      x22, REG(22)(sp)
    ld      x23, REG(23)(sp)
    ld      x24, REG(24)(sp)
    ld      x25, REG(25)(sp)
    ld      x26, REG(26)(sp)
    ld      x27, REG(27)(sp)
    ld      x28, REG(28)(sp)
    ld      x29, REG(29)(sp)
    ld      x30, REG(30)(sp)
    ld      x31, REG(31)(sp)
    ld      x5,  REG(5)(sp)             // t0 en dernier : il servait de brouillon

    // sp est restauré par le décalage, et non depuis le cadre : une trappe venue
    // du mode superviseur reprend forcément sur la même pile.
    addi    sp, sp, FRAME_SIZE
    sret

    .size trap_entry, . - trap_entry
