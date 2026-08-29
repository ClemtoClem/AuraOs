/* ==========================================================================
 * linker.ld — Disposition mémoire du noyau x86_64 (chargé par GRUB2)
 *
 * L'adresse 1 Mio est le plus bas emplacement libre en mémoire conventionnelle :
 * en dessous se trouvent la table des vecteurs du BIOS, la zone EBDA et le
 * framebuffer VGA.
 * ========================================================================== */

ENTRY(start)

SECTIONS
{
    . = 1M;

    _kernel_start = .;

    /* L'en-tête Multiboot2 doit se situer dans les 32768 premiers octets de
     * l'image : le placer en tout premier garantit que GRUB le trouve. */
    .boot :
    {
        KEEP(*(.multiboot_header))
    }

    .text ALIGN(4K) :
    {
        *(.text .text.*)
    }

    .rodata ALIGN(4K) :
    {
        *(.rodata .rodata.*)
    }

    .data ALIGN(4K) :
    {
        *(.data .data.*)
    }

    /* .bss est alignée sur une page car boot.asm y place les tables de
     * traduction, dont le processeur exige un alignement de 4 Kio. */
    .bss ALIGN(4K) :
    {
        _bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4K);
        _bss_end = .;
    }

    _kernel_end = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame_hdr)
    }
}
