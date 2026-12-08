/* ==========================================================================
 * linker.ld — Disposition mémoire du noyau RISC-V 64 (machine `virt` de QEMU)
 *
 * La RAM de la machine virt commence à 0x8000_0000, mais les deux premiers
 * mégaoctets sont occupés par le firmware OpenSBI, qui s'y charge avant nous.
 * 0x8020_0000 est l'adresse conventionnelle vers laquelle il saute ensuite.
 * ========================================================================== */

ENTRY(_start)

SECTIONS
{
    . = 0x80200000;

    _kernel_start = .;

    .text :
    {
        KEEP(*(.text.boot))     /* _start doit rester à la toute première adresse */
        *(.text .text.*)
    }

    .rodata ALIGN(4K) :
    {
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)  /* Petites données en lecture seule, adressées par gp */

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

        /* Le code RISC-V accède aux petites variables par un décalage signé de
           12 bits depuis gp : elles doivent donc rester groupées et centrées
           autour de __global_pointer$. */
        . = ALIGN(8);
        PROVIDE(__global_pointer$ = . + 0x800);
        *(.sdata .sdata.*)
    }

    .bss ALIGN(4K) :
    {
        _bss_start = .;
        *(.sbss .sbss.*)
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
        *(.riscv.attributes)
    }
}
