OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start32)

SECTIONS
{
    . = 0x10000;

    .text : {
        *(.text.boot32)
        *(.text.boot64)
        *(.text*)
    }

    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }

    . = ALIGN(4096);
    .ptables (NOLOAD) : {
        *(.ptables)
    }

    . = 0x100000;              /* bss 放到 1 MiB 以上, 避开 VGA/EBDA 低内存 */
    __bss_start = .;
    .bss (NOLOAD) : {
        *(.bss*)
        *(COMMON)
    }
    . = ALIGN(4096);
    __bss_end = .;

    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) *(.gnu*) }
}
