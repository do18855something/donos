OUTPUT_FORMAT(elf32-i386)
ENTRY(_start)

SECTIONS
{
    . = 0x10000;

    .text : {
        *(.multiboot)
        *(.text.boot32)
        *(.text*)
    }

    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }

    . = ALIGN(16);
    __bss32_start = .;
    .bss : {
        *(.bss*)
        *(COMMON)
    }
    __bss32_end = .;

    . = 0x100000;
    .kernel64 : { *(.kernel64) }

    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) *(.gnu*) }
}
