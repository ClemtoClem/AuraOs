; ============================================================================
; context.asm — Commutation de contexte matériel x86_64
;
; L'ABI SysV garantit que rbx, rbp et r12..r15 survivent à un appel de fonction :
; ce sont donc les seuls registres qu'un changement de contexte coopératif doit
; sauvegarder, en plus de RFLAGS. Tout le reste appartient déjà à l'appelant.
; ============================================================================

extern HalThreadExit

section .text
bits 64

; void SwitchContext(Context* from /* rdi */, Context* to /* rsi */)
global SwitchContext
SwitchContext:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    pushfq

    mov [rdi], rsp                          ; from->stack_pointer = RSP courant
    mov rsp, [rsi]                          ; RSP = to->stack_pointer

    popfq
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret                                     ; Reprend à l'adresse de retour du fil cible

; [[noreturn]] void StartContext(Context* to /* rdi */)
global StartContext
StartContext:
    mov rsp, [rdi]

    popfq
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret

; Adresse de retour placée par CreateContext au sommet d'une pile neuve.
; RBX contient le point d'entrée du fil et R12 son argument.
global ThreadTrampoline
ThreadTrampoline:
    mov rdi, r12                            ; Argument 1 : argument du fil
    call rbx                                ; entry(argument)
    call HalThreadExit                      ; Ne revient jamais
    ud2                                     ; Filet de sécurité

; Le noyau n'a pas besoin d'une pile executable ; sans cette section, ld le
; suppose et emet un avertissement.
section .note.GNU-stack noalloc noexec nowrite progbits
