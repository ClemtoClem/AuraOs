// ============================================================================
// boot.S — Stub de démarrage RISC-V 64 bits
//
// Sur RISC-V, un firmware en mode machine (OpenSBI sur la machine `virt` de
// QEMU) s'exécute avant nous : il initialise le matériel, puis saute ici en
// mode superviseur avec
//     a0 = identifiant du hart (cœur) courant
//     a1 = adresse du blob Device Tree
//
// Le travail restant est donc plus léger que sur x86 ou ARM : il n'y a ni mode
// à changer, ni niveau d'exception à quitter. Ce stub doit seulement parquer
// les harts secondaires, installer une pile, effacer .bss, armer le vecteur de
// trappes et appeler kmain.
// ============================================================================

#define STACK_SIZE 16384

    .section .text.boot, "ax"
    .global _start
    .type   _start, @function

_start:
    // Les interruptions ne doivent pas survenir avant que stvec ne pointe sur
    // du code valide : une trappe prise maintenant partirait à l'aveugle.
    csrw    sie, zero
    csrci   sstatus, 2                  // sstatus.SIE = 0

    // --- Designation du hart d'amorcage ---
    //
    // Ne PAS se fier au numero de hart. Sous OpenSBI, c'est le firmware qui
    // choisit lequel demarrer, et ce n'est pas toujours le zero : avec quatre
    // harts, il annonce couramment « Boot HART ID : 1 ». Filtrer sur a0 == 0
    // parquait alors le seul hart en vie, et la machine restait muette.
    //
    // Le premier arrive revendique le role, quel que soit son numero. Le test
    // couvre les deux modeles de demarrage : celui d'OpenSBI, qui ne lance que
    // le hart d'amorcage, et celui d'un firmware qui les relacherait tous ici.
    //
    // Le drapeau vit en .data et non en .bss : il est consulte avant l'effacement
    // de .bss, et n'aurait donc aucune valeur garantie s'il y residait.
    la      t0, riscv64_boot_claimed
    li      t1, 1
    amoswap.w t2, t1, (t0)
    bnez    t2, .Lpark_secondary

    // a0 (hartid) et a1 (DTB) sont mis à l'abri dans des registres sauvegardés
    // par l'appelé, qu'aucune des étapes suivantes n'écrase.
    mv      s0, a0
    mv      s1, a1

    // --- Pointeur global ---
    // Le compilateur adresse les petites variables par un decalage depuis gp.
    // Le chargement de gp doit echapper a la relaxation de l'editeur de liens,
    // qui le remplacerait sinon par un acces... relatif a gp lui-meme.
    .option push
    .option norelax
    la      gp, __global_pointer$
    .option pop

    // --- Pile ---
    la      sp, boot_stack_top

    // --- Effacement de .bss ---
    // Les tables de traduction y résident : leurs entrées doivent être nulles.
    la      t0, _bss_start
    la      t1, _bss_end
.Lzero_bss:
    bgeu    t0, t1, .Lbss_done
    sd      zero, 0(t0)
    addi    t0, t0, 8
    j       .Lzero_bss
.Lbss_done:

    // --- Vecteur de trappes (voir trap.S) ---
    // Les deux bits de poids faible de stvec codent le mode : 0 = direct, toutes
    // les causes partant sur la même adresse. D'où l'alignement sur 4 octets.
    la      t0, trap_entry
    csrw    stvec, t0

    // sscratch vaut zéro tant que le noyau ne s'exécute qu'en mode superviseur ;
    // il servira à retrouver la pile noyau lors d'une trappe venue du mode U.
    csrw    sscratch, zero

    // Conserver l'identifiant du hart d'amorçage pour HAL::CPU::CoreId.
    la      t0, riscv64_boot_hart
    sd      s0, 0(t0)

    // --- Appel du noyau : kmain(arg0 = 0, arg1 = adresse du DTB) ---
    // arg0 porte le magic Multiboot2 sur x86_64 et n'a pas d'équivalent ici ;
    // la signature reste commune à toutes les architectures.
    li      a0, 0
    mv      a1, s1
    call    kmain

    // kmain ne doit jamais revenir.
.Lhang:
    csrw    sie, zero
    csrci   sstatus, 2
    wfi
    j       .Lhang

.Lpark_secondary:
    // WFI peut se réveiller spontanément : la boucle est donc indispensable.
    wfi
    j       .Lpark_secondary

    .size _start, . - _start

// ----------------------------------------------------------------------------
// Revendication du role de hart d'amorcage
// ----------------------------------------------------------------------------
// En .data : sa valeur doit etre nulle des le chargement de l'image, avant que
// le moindre hart n'ait efface .bss.
    .section .data, "aw", @progbits
    .align 2
riscv64_boot_claimed:
    .word 0

// ----------------------------------------------------------------------------
// Pile de démarrage et identifiant du hart d'amorçage
// ----------------------------------------------------------------------------
    .section .bss, "aw", @nobits
    .align 4                            // 2^4 = 16 octets, alignement de pile
boot_stack_bottom:
    .space STACK_SIZE
    .global boot_stack_top
boot_stack_top:

    .align 3
    .global riscv64_boot_hart
riscv64_boot_hart:
    .space 8
