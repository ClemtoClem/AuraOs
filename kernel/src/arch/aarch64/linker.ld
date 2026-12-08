/* ==========================================================================
 * linker.ld — Disposition mémoire du noyau AArch64 (machine `virt` de QEMU)
 *
 * La RAM de la machine virt commence à 0x4000_0000. QEMU charge une image
 * `-kernel` à 0x4008_0000, soit 512 Kio plus haut, laissant la place au DTB
 * qu'il dépose en début de RAM.
 * ========================================================================== */

ENTRY(_start)

SECTIONS
{
    . = 0x40080000;

    _kernel_start = .;

    .text :
    {
        KEEP(*(.text.boot))     /* _start doit rester la toute première adresse */
        *(.text .text.*)
    }

    .rodata ALIGN(4K) :
    {
        *(.rodata .rodata.*)

        /* Descripteurs de tests deposes par REGISTER_TEST. KEEP les protege de
           tout elagage, et les deux bornes permettent au lanceur de parcourir
           le tableau sans qu'aucun constructeur statique n'ait ete execute. */
        . = ALIGN(8);
        __ktests_start = .;
        KEEP(*(ktests))
        __ktests_end = .;

        /* Descripteurs d'applications userland, deposes par APP_REGISTER. */
        . = ALIGN(8);
        __user_apps_start = .;
        KEEP(*(user_apps))
        __user_apps_end = .;
    }

    .data ALIGN(4K) :
    {
        *(.data .data.*)
    }

    /* .bss est alignée sur une page : elle héberge les tables de traduction,
     * que la MMU exige alignées sur 4 Kio. */
    .bss ALIGN(4K) :
    {
        _bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4K);
        _bss_end = .;
    }

    _kernel_end = .;

    /* Taille totale en memoire, .bss comprise : l'en-tete d'image AArch64 doit
       l'annoncer au chargeur, et une soustraction de deux symboles n'est pas
       calculable a l'assemblage. */
    _kernel_size = _kernel_end - _kernel_start;

    /DISCARD/ :
    {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame_hdr)
    }
}
