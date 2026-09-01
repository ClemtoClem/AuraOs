; ============================================================================
; trampoline.asm — Réveil d'un cœur secondaire x86_64
;
; C'est le passage le plus contraint des trois architectures. Un cœur réveillé
; par la séquence INIT-SIPI-SIPI démarre :
;
;   - en MODE RÉEL 16 bits, comme au tout premier instant d'un PC ;
;   - sans pagination, sans GDT, sans IDT ;
;   - à l'adresse `vecteur << 12`, où le vecteur tient sur huit bits — donc
;     OBLIGATOIREMENT sous le premier mégaoctet.
;
; Ce code doit donc refaire, en quelques dizaines d'instructions, tout le chemin
; que `boot.asm` avait parcouru : mode protégé, PAE, Long Mode, pagination.
;
; Il est assemblé ici mais RECOPIÉ à l'exécution dans une page basse, puisque le
; noyau, lui, est chargé bien au-dessus du mégaoctet. Toutes ses adresses sont
; donc relatives à sa base de recopie.
; ============================================================================

TRAMPOLINE_BASE equ 0x8000          ; page de recopie, alignée sur 4 Kio

; Décalages des paramètres que le cœur d'amorçage dépose en fin de page.
DATA_OFFSET     equ 0xF00
D_PML4          equ DATA_OFFSET + 0x00
D_STACK         equ DATA_OFFSET + 0x08
D_ENTRY         equ DATA_OFFSET + 0x10

    section .text.trampoline
    bits 16
    global x86_64_trampoline_start
    global x86_64_trampoline_end

x86_64_trampoline_start:
    cli
    cld

    ; En mode réel, CS vaut le vecteur du SIPI et IP vaut zéro : les données se
    ; trouvent donc à un décalage connu depuis le début de cette page.
    xor     ax, ax
    mov     ds, ax
    mov     es, ax
    mov     ss, ax

    ; --- GDT provisoire, en 32 bits puis 64 ---
    lgdt    [TRAMPOLINE_BASE + gdt_pointer - x86_64_trampoline_start]

    ; --- Pagination : la table du noyau, transmise par le cœur d'amorçage ---
    mov     eax, [TRAMPOLINE_BASE + D_PML4]
    mov     cr3, eax

    ; --- PAE, indispensable au Long Mode ---
    mov     eax, cr4
    or      eax, 1 << 5                 ; CR4.PAE
    mov     cr4, eax

    ; --- Long Mode et bit NX ---
    mov     ecx, 0xC0000080             ; IA32_EFER
    rdmsr
    or      eax, (1 << 8) | (1 << 11)   ; LME | NXE
    wrmsr

    ; --- Pagination et mode protégé d'un coup ---
    mov     eax, cr0
    or      eax, (1 << 31) | (1 << 0)   ; PG | PE
    mov     cr0, eax

    ; Le saut lointain valide le sélecteur 64 bits et vide la file d'instructions.
    jmp     0x08:(TRAMPOLINE_BASE + long_mode - x86_64_trampoline_start)

    bits 64
long_mode:
    mov     ax, 0x10
    mov     ds, ax
    mov     es, ax
    mov     ss, ax
    mov     fs, ax
    mov     gs, ax

    ; La pile réservée à ce cœur, puis le point d'entrée C++. Les deux ont été
    ; déposés par le cœur d'amorçage avant le réveil.
    mov     rsp, [TRAMPOLINE_BASE + D_STACK]
    xor     rbp, rbp

    ; L'identifiant matériel n'est pas transmis : le cœur le lira lui-même par
    ; CPUID, comme le fait HAL::CPU::CoreId.
    xor     rdi, rdi

    mov     rax, [TRAMPOLINE_BASE + D_ENTRY]
    call    rax

.hang:
    cli
    hlt
    jmp     .hang

; ----------------------------------------------------------------------------
; GDT provisoire : le strict nécessaire pour atteindre le Long Mode
; ----------------------------------------------------------------------------
    align 8
gdt_start:
    dq 0x0000000000000000               ; nul, exigé par l'architecture
    dq 0x00AF9A000000FFFF               ; 0x08 : code 64 bits
    dq 0x00CF92000000FFFF               ; 0x10 : données
gdt_end:

    align 8
gdt_pointer:
    dw gdt_end - gdt_start - 1
    dq TRAMPOLINE_BASE + gdt_start - x86_64_trampoline_start

x86_64_trampoline_end:

; Le trampoline ne demande pas de pile executable : sans cette note, l'editeur
; de liens le suppose et marque toute l'image comme telle.
    section .note.GNU-stack noalloc noexec nowrite progbits
