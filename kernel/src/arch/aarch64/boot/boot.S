// ============================================================================
// boot.S — Stub de démarrage AArch64
//
// Contrairement au x86, aucun bootloader ne prépare le terrain : le firmware
// (ou QEMU avec -kernel) saute directement sur la première instruction de
// l'image, tous les cœurs en même temps, avec x0 = adresse du Device Tree.
//
// Ce stub doit donc :
//   1. parquer les cœurs secondaires,
//   2. redescendre au niveau d'exception EL1 si on démarre plus haut,
//   3. installer une pile et effacer .bss,
//   4. armer la table des vecteurs, puis appeler kmain.
// ============================================================================

#define STACK_SIZE  262144

// --- En-tete d'image Linux AArch64 ---
// Decalage de chargement depuis la base de la RAM (0x4000_0000 sur la machine
// `virt`), soit l'adresse 0x4008_0000 attendue par le script d'edition de liens.
#define IMAGE_TEXT_OFFSET 0x80000
// bit 0 : boutisme (0 = little-endian)
// bits 1-2 : granule de pagination (1 = 4 Kio)
// bit 3 : placement physique libre
#define IMAGE_FLAGS ((1 << 1) | (1 << 3))

// --- Bits de SPSR_EL2/EL3 utilisés lors de la bascule vers EL1 ---
#define SPSR_EL1H   0x5         // Mode EL1 avec la pile dédiée SP_EL1
#define SPSR_MASK_D (1 << 9)    // Debug masqué
#define SPSR_MASK_A (1 << 8)    // SError masquée
#define SPSR_MASK_I (1 << 7)    // IRQ masquée
#define SPSR_MASK_F (1 << 6)    // FIQ masquée
#define SPSR_EL2H   0x9         // Mode EL2 avec la pile dédiée SP_EL2
#define SPSR_MASKS  (SPSR_MASK_D | SPSR_MASK_A | SPSR_MASK_I | SPSR_MASK_F)
#define SPSR_TO_EL1 (SPSR_EL1H | SPSR_MASKS)
#define SPSR_TO_EL2 (SPSR_EL2H | SPSR_MASKS)

    .section .text.boot, "ax"
    .global _start
    .type   _start, %function

// ----------------------------------------------------------------------------
// En-tete d'image Linux AArch64 (64 octets)
//
// C'est l'equivalent ARM de l'en-tete Multiboot2 du x86 : sans lui, un
// chargeur (QEMU comme U-Boot) considere l'image comme un binaire nu, la place
// ou bon lui semble et ne transmet aucun Device Tree. Avec lui, l'image est
// chargee a l'adresse demandee et x0 recoit l'adresse du DTB.
//
// Les deux premiers mots doivent etre du code executable : le premier saute
// par-dessus le reste de l'en-tete.
// ----------------------------------------------------------------------------
_start:
    b       .Lentry                             // code0 : saut par-dessus l'en-tete
    .long   0                                   // code1 : reserve
    .quad   IMAGE_TEXT_OFFSET                   // decalage depuis la base de la RAM
    .quad   _kernel_size                        // taille en memoire, .bss comprise
    .quad   IMAGE_FLAGS
    .quad   0                                   // reserve
    .quad   0                                   // reserve
    .quad   0                                   // reserve
    .ascii  "ARM\x64"                           // magic identifiant une image AArch64
    .long   0                                   // decalage de l'en-tete PE (inutilise)

.Lentry:
    // --- Parquage des cœurs secondaires ---
    // MPIDR_EL1.Aff0 identifie le cœur au sein du cluster : seul le cœur 0
    // poursuit le démarrage, les autres attendent un événement.
    mrs     x1, mpidr_el1
    and     x1, x1, #0xFF
    cbz     x1, .Lprimary_core

.Lpark_secondary:
    wfe
    b       .Lpark_secondary

// ----------------------------------------------------------------------------
// Point d'entrée des cœurs secondaires
// ----------------------------------------------------------------------------
// Atteint par l'appel PSCI CPU_ON. Le cœur arrive au même niveau d'exception
// que l'appelant — EL1 — avec la MMU éteinte et x0 portant le « context_id »
// transmis à l'appel : ici, le sommet de la pile réservée à ce cœur.
//
// L'identifiant matériel n'est pas transmis : le cœur le lit lui-même dans
// MPIDR_EL1, ce qui évite d'avoir à le faire tenir dans le seul argument que
// PSCI accepte.
    .section .text.boot, "ax"
    .global aarch64_secondary_entry
    .type   aarch64_secondary_entry, @function

aarch64_secondary_entry:
    msr     daifset, #3                 // ni IRQ ni FIQ avant VBAR_EL1

    mov     sp, x0                      // la pile, avant tout appel

    // FP/SIMD doit etre ouvert avant le premier SwitchContext : celui-ci
    // sauvegarde q0..q31 et une trappe ici tuerait le coeur secondaire.
    mov     x1, #(3 << 20)
    msr     cpacr_el1, x1
    isb

    // Table des vecteurs : une exception prise pendant l'initialisation doit
    // déjà être rattrapable.
    ldr     x1, =exception_vectors
    msr     vbar_el1, x1
    isb

    // Identifiant matériel = les quatre champs d'affinité de MPIDR_EL1, recollés
    // comme le fait HAL::CPU::CoreId : Aff0..Aff2 en bits 0..23, Aff3 en 24..31.
    mrs     x2, mpidr_el1
    and     x0, x2, #0x00ffffff
    ubfx    x3, x2, #32, #8
    orr     x0, x0, x3, lsl #24

    bl      SecondaryEntry

.Lsecondary_hang:
    wfi
    b       .Lsecondary_hang

    .size aarch64_secondary_entry, . - aarch64_secondary_entry

.Lprimary_core:
    // x0 contient l'adresse du DTB fournie par le firmware : on la met de côté
    // dans x19, registre callee-saved qu'aucune des étapes suivantes n'écrase.
    mov     x19, x0

    // --- Descente au niveau d'exception EL1 ---
    mrs     x1, CurrentEL
    lsr     x1, x1, #2              // CurrentEL[3:2] = niveau courant
    cmp     x1, #1
    b.eq    .Lat_el1
    cmp     x1, #2
    b.eq    .Lfrom_el2

    // --- Démarrage en EL3 (firmware sécurisé) : passage en EL2 non sécurisé ---
    // SCR_EL3 : NS(0) + RW(10) = les niveaux inférieurs sont non sécurisés et
    // en AArch64 ; HCE(8) autorise l'instruction HVC.
    mov     x2, #(1 << 0)
    orr     x2, x2, #(1 << 10)
    orr     x2, x2, #(1 << 8)
    msr     scr_el3, x2

    mov     x2, #SPSR_TO_EL2        // On ne descend que d'un niveau à la fois
    msr     spsr_el3, x2
    adr     x2, .Lfrom_el2
    msr     elr_el3, x2
    eret

.Lfrom_el2:
    // --- Configuration d'EL2 avant de rendre la main à EL1 ---
    // HCR_EL2.RW : EL1 s'exécutera en AArch64 et non en AArch32.
    mov     x2, #(1 << 31)
    msr     hcr_el2, x2

    // Le compteur générique doit rester lisible depuis EL1 sans décalage :
    // CNTHCTL_EL2.{EL1PCEN,EL1PCTEN} et un offset virtuel nul.
    mrs     x2, cnthctl_el2
    orr     x2, x2, #3
    msr     cnthctl_el2, x2
    msr     cntvoff_el2, xzr

    // SCTLR_EL1 remis à un état connu : MMU, caches et vérification
    // d'alignement désactivés, little-endian.
    mov     x2, xzr
    msr     sctlr_el1, x2

    // La pile d'EL1 doit exister avant l'ERET, qui bascule dessus.
    ldr     x2, =boot_stack_top
    msr     sp_el1, x2

    mov     x2, #SPSR_TO_EL1
    msr     spsr_el2, x2
    adr     x2, .Lat_el1
    msr     elr_el2, x2
    eret

.Lat_el1:
    // --- À partir d'ici on est en EL1, pile SP_EL1 sélectionnée ---
    ldr     x1, =boot_stack_top
    mov     sp, x1

    // Autoriser l'acces aux registres FP/SIMD : le userland peut desormais
    // utiliser des flottants, et une trappe ici serait fatale.
    mov     x1, #(3 << 20)          // CPACR_EL1.FPEN = 0b11
    msr     cpacr_el1, x1
    isb

    // --- Effacement de .bss ---
    // Les tables de traduction y résident : leurs entrées doivent être nulles.
    ldr     x1, =_bss_start
    ldr     x2, =_bss_end
.Lzero_bss:
    cmp     x1, x2
    b.hs    .Lbss_done
    str     xzr, [x1], #8
    b       .Lzero_bss
.Lbss_done:

    // --- Table des vecteurs d'exception (voir vectors.S) ---
    ldr     x1, =exception_vectors
    msr     vbar_el1, x1
    isb

    // --- Appel du noyau : kmain(arg0 = 0, arg1 = adresse du DTB) ---
    // arg0 est réservé au magic Multiboot2 sur x86_64 ; il n'a pas d'équivalent
    // ici, la signature reste commune aux deux architectures.
    mov     x0, xzr
    mov     x1, x19
    bl      kmain

    // kmain ne doit jamais revenir.
.Lhang:
    msr     daifset, #0xF
    wfi
    b       .Lhang

    .size _start, . - _start

// ----------------------------------------------------------------------------
// Pile de démarrage
// ----------------------------------------------------------------------------
    .bss
    // Sur AArch64, .align prend un exposant : 4 signifie 2^4 = 16 octets, soit
    // l'alignement de pile exige par l'architecture.
    .align 4
boot_stack_bottom:
    .space STACK_SIZE
    .global boot_stack_top
boot_stack_top:
