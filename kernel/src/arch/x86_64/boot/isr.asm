; ============================================================================
; isr.asm — Points d'entrée des 256 vecteurs d'interruption x86_64
;
; Le processeur ne transmet pas le numéro du vecteur au gestionnaire : chaque
; vecteur a donc besoin de son propre stub, qui empile ce numéro avant de
; rejoindre le chemin commun. Certaines exceptions empilent en plus un code
; d'erreur matériel ; pour les autres on empile un zéro afin que la disposition
; de la pile soit identique dans tous les cas.
; ============================================================================

extern x86_64_InterruptDispatch

section .text
bits 64

; ----------------------------------------------------------------------------
; Chemin commun : sauvegarde des registres, appel du répartiteur C++, retour.
; ----------------------------------------------------------------------------
isr_common:
    ; Ordre d'empilement inverse de la déclaration de x86_64::Registers : le
    ; dernier registre empilé (r15) se retrouve à l'adresse la plus basse, donc
    ; en premier champ de la structure.
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15

    cld                                     ; L'ABI SysV exige DF = 0 à l'entrée

    mov rdi, rsp                            ; Argument 1 : pointeur sur les registres
    call x86_64_InterruptDispatch

    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax

    add rsp, 16                             ; Retirer le numéro de vecteur et le code d'erreur
    iretq

; ----------------------------------------------------------------------------
; Génération des stubs
; ----------------------------------------------------------------------------

; Vecteur sans code d'erreur matériel : on en empile un factice.
%macro ISR_NO_ERROR_CODE 1
isr_stub_%1:
    push qword 0
    push qword %1
    jmp isr_common
%endmacro

; Vecteur dont le processeur a déjà empilé le code d'erreur.
%macro ISR_WITH_ERROR_CODE 1
isr_stub_%1:
    push qword %1
    jmp isr_common
%endmacro

%assign vector 0
%rep 256
    ; Seules ces exceptions empilent un code d'erreur :
    ; 8 (#DF), 10 (#TS), 11 (#NP), 12 (#SS), 13 (#GP), 14 (#PF),
    ; 17 (#AC), 21 (#CP), 29 (#VC) et 30 (#SX).
    %if vector == 8  || vector == 10 || vector == 11 || vector == 12 || \
        vector == 13 || vector == 14 || vector == 17 || vector == 21 || \
        vector == 29 || vector == 30
        ISR_WITH_ERROR_CODE vector
    %else
        ISR_NO_ERROR_CODE vector
    %endif
    %assign vector vector + 1
%endrep

; ----------------------------------------------------------------------------
; Table des adresses des stubs, consommée par idt.cpp pour remplir l'IDT.
; ----------------------------------------------------------------------------
section .rodata
align 8
global isr_stub_table
isr_stub_table:
%assign vector 0
%rep 256
    dq isr_stub_ %+ vector
    %assign vector vector + 1
%endrep

; Le noyau n'a pas besoin d'une pile executable ; sans cette section, ld le
; suppose et emet un avertissement.
section .note.GNU-stack noalloc noexec nowrite progbits
