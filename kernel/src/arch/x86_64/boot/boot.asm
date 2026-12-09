; ============================================================================
; boot.asm — Trampoline de démarrage x86_64 (Multiboot2 -> Long Mode -> kmain)
;
; GRUB2 nous rend la main en mode protégé 32 bits, pagination désactivée,
; interruptions masquées, avec EAX = magic Multiboot2 et EBX = pointeur vers la
; structure d'information. Le noyau étant compilé en 64 bits, aucune ligne de
; C++ ne peut s'exécuter avant que ce fichier n'ait fait passer le processeur
; en Long Mode.
; ============================================================================

MULTIBOOT2_MAGIC        equ 0xE85250D6      ; Magic du *header* (dans le binaire)
MULTIBOOT2_ARCHITECTURE equ 0               ; 0 = i386 mode protégé 32 bits
MULTIBOOT2_BOOT_MAGIC   equ 0x36D76289      ; Magic reçu dans EAX au démarrage

STACK_SIZE              equ 262144          ; 256 Kio : tests userland et appels imbriques
PAGE_PRESENT_WRITE      equ 0b11            ; Présent + Inscriptible
PAGE_HUGE               equ 0b10000000      ; Page de 2 Mio (bit PS de l'entrée PD)

; ----------------------------------------------------------------------------
; En-tête Multiboot2 : doit se trouver dans les 32768 premiers octets du binaire
; et être aligné sur 8 octets. Le script d'édition de liens place la section
; .multiboot_header tout au début de l'image.
; ----------------------------------------------------------------------------
section .multiboot_header
align 8
header_start:
    dd MULTIBOOT2_MAGIC
    dd MULTIBOOT2_ARCHITECTURE
    dd header_end - header_start
    ; Somme de contrôle : la somme des quatre champs doit valoir 0 sur 32 bits.
    dd 0x100000000 - (MULTIBOOT2_MAGIC + MULTIBOOT2_ARCHITECTURE + (header_end - header_start))

    ; Tag framebuffer (type 5) : sans lui, GRUB reste en mode texte et ne
    ; fournit aucun tag 8. Le noyau demanderait alors un affichage lineaire
    ; que le chargeur n'a jamais etabli.
    align 8
    dw 5
    dw 0
    dd 20
    ; Resolution preferee : 4K. GRUB essaie ce mode, puis toute profondeur
    ; pour la meme resolution, puis « auto » — ce dernier choisit le mode
    ; natif annonce par l'ecran (EDID), donc 1080p sur une dalle 1080p.
    ; Laisser 0 ici ne signifie pas « le meilleur mode » : le pilote VBE
    ; retombe alors sur le mode prefere du firmware, souvent 800x600.
    dd 3840
    dd 2160
    dd 32

    ; Tag de fin (type 0, flags 0, taille 8)
    align 8
    dw 0
    dw 0
    dd 8
header_end:

; ----------------------------------------------------------------------------
; Données non initialisées : tables de pages et pile de démarrage.
; L'alignement sur 4096 est garanti par le script d'édition de liens, qui aligne
; la section .bss elle-même sur une page.
; ----------------------------------------------------------------------------
section .bss
align 4096
global boot_pml4
global boot_pdpt
global boot_pd
boot_pml4:      resb 4096                   ; Page Map Level 4
boot_pdpt:      resb 4096                   ; Page Directory Pointer Table
boot_pd:        resb 4096                   ; Page Directory (512 x 2 Mio = 1 Gio)

align 16
stack_bottom:   resb STACK_SIZE
global boot_stack_top
boot_stack_top:

; ----------------------------------------------------------------------------
; Code 32 bits
; ----------------------------------------------------------------------------
section .text
global start
extern kmain
extern _bss_start
extern _bss_end

bits 32
start:
    cli                                     ; GRUB les masque déjà, on n'en dépend pas

    ; --- Sauvegarde immédiate des paramètres Multiboot2 ---
    ; Aucun registre n'est sûr par la suite (le `rep stosd` détruit EAX/ECX/EDI),
    ; et .data n'est pas effacée : on y range les deux valeurs tout de suite.
    ; Le magic n'est pas validé ici : c'est kmain qui décidera quoi en faire,
    ; une fois la console de diagnostic disponible.
    mov [saved_magic], eax
    mov [saved_mbi], ebx

    ; --- Mise à zéro de .bss ---
    ; Les tables de pages y résident : leurs entrées doivent impérativement être
    ; nulles avant qu'on ne remplisse les quelques entrées utiles.
    mov edi, _bss_start
    mov ecx, _bss_end
    sub ecx, edi
    add ecx, 3
    shr ecx, 2                              ; nombre de dwords à effacer
    xor eax, eax
    rep stosd

    mov esp, boot_stack_top                 ; La pile n'est utilisable qu'à partir d'ici

    ; --- Construction des tables de pages ---
    ; Identity mapping du premier Gio via des pages de 2 Mio : suffisant pour le
    ; noyau, la pile, le tas statique, le framebuffer VGA et les MMIO bas.
    mov eax, boot_pdpt
    or  eax, PAGE_PRESENT_WRITE
    mov [boot_pml4], eax                    ; PML4[0] -> PDPT

    mov eax, boot_pd
    or  eax, PAGE_PRESENT_WRITE
    mov [boot_pdpt], eax                    ; PDPT[0] -> PD

    xor ecx, ecx                            ; index d'entrée (0..511)
    mov eax, PAGE_PRESENT_WRITE | PAGE_HUGE ; adresse physique 0 + attributs
.map_pd:
    ; La moitié haute de l'entrée reste nulle : .bss vient d'être effacée.
    mov [boot_pd + ecx * 8], eax
    add eax, 0x200000                       ; page physique suivante (+2 Mio)
    inc ecx
    cmp ecx, 512
    jl  .map_pd

    ; --- CR3 = adresse physique de la PML4 ---
    mov eax, boot_pml4
    mov cr3, eax

    ; --- CR4.PAE : obligatoire avant tout passage en Long Mode ---
    mov eax, cr4
    or  eax, 1 << 5
    mov cr4, eax

    ; --- EFER.LME (Long Mode Enable) + EFER.NXE (bit No-Execute) ---
    mov ecx, 0xC0000080
    rdmsr
    or  eax, (1 << 8) | (1 << 11)
    wrmsr

    ; --- CR0.PG + CR0.WP : la pagination prend effet immédiatement ---
    mov eax, cr0
    or  eax, (1 << 31) | (1 << 16)
    mov cr0, eax

    ; --- GDT 64 bits temporaire, puis saut lointain pour recharger CS ---
    ; Le processeur n'est réellement en 64 bits qu'une fois CS rechargé avec un
    ; descripteur dont le bit L est armé : le `jmp far` purge le pipeline.
    lgdt [gdt64.pointer]
    jmp gdt64.code_segment:long_mode_start

; ----------------------------------------------------------------------------
; Code 64 bits
; ----------------------------------------------------------------------------
bits 64
long_mode_start:
    ; Les registres de segment n'ont plus de rôle en mode long : on les neutralise.
    xor ax, ax
    mov ss, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    mov rsp, boot_stack_top
    xor rbp, rbp                            ; Termine proprement le déroulé de pile

    ; Arguments SysV de kmain : RDI = magic, RSI = pointeur MBI2.
    ; Les `mov` 32 bits garantissent l'extension à zéro des bits 32..63.
    mov edi, dword [rel saved_magic]
    mov esi, dword [rel saved_mbi]

    call kmain

    ; kmain ne doit jamais revenir ; si cela arrive, on fige le processeur.
.hang:
    cli
    hlt
    jmp .hang

; ----------------------------------------------------------------------------
; Données
; ----------------------------------------------------------------------------
section .data
align 4
saved_magic:    dd 0                        ; Magic Multiboot2 reçu de GRUB (EAX)
saved_mbi:      dd 0                        ; Pointeur vers la structure MBI2 (EBX)

section .rodata
align 8
gdt64:
    dq 0                                    ; Descripteur nul obligatoire
.code_segment: equ $ - gdt64
    ; Code 64 bits : Executable(43) | Descriptor type(44) | Present(47) | Long mode(53)
    dq (1 << 43) | (1 << 44) | (1 << 47) | (1 << 53)
.data_segment: equ $ - gdt64
    ; Données : Descriptor type(44) | Present(47) | Writable(41)
    dq (1 << 41) | (1 << 44) | (1 << 47)
.pointer:
    dw $ - gdt64 - 1                        ; Limite = taille - 1
    dq gdt64

; Le noyau n'a pas besoin d'une pile executable ; sans cette section, ld le
; suppose et emet un avertissement.
section .note.GNU-stack noalloc noexec nowrite progbits
