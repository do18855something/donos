/* DONOS x86_64 CD-ROM (El Torito no-emulation) 引导头
 *
 * ISO 里的 boot image 布局:
 *   第 0 个 2048 字节块: 本 loader (偏移 0x08..0x3F 留给 xorriso 的 boot info table)
 *   第 1 个块起        : stage2 (32 位引导 + 64 位内核, 链接地址 0x7E00)
 *
 * BIOS 只把第 0 块加载到 0x7C00 并跳转; loader 用 int 13h AH=42h
 * 按 boot info table 里的 LBA 把 stage2 读到 0x7E00, 再切保护模式。 */

.set STAGE2_SEG, 0x07E0          /* 0x7E00 */

.code16
.section .text
.global _start
_start:
    jmp     real_start
    .org 0x40                    /* 0x08..0x3F 是 boot info table */

real_start:
    cli
    xor     %ax, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %ss
    mov     $0x7C00, %sp

    /* A20 */
    inb     $0x92, %al
    or      $0x02, %al
    and     $0xFE, %al
    outb    %al, $0x92

    /* stage2 的 LBA = boot image 的 LBA + 1 (boot info table 第 8 字节起, 小端) */
    movl    0x7C08, %eax
    addl    $(LBA_BIAS), %eax      /* xorriso 的 boot info table 记的是 LBA-18 */
    movw    %ax, dap_lba
    shrl    $16, %eax
    movw    %ax, dap_lba+2
    shrl    $16, %eax
    movw    %ax, dap_lba+4
    shrl    $16, %eax
    movw    %ax, dap_lba+6

    movw    $STAGE2_SEG, dap_seg
    movw    $(STAGE2_SECTORS), dap_count

    mov     $dap, %si
    mov     $0x42, %ah
    int     $0x13
    jc      disk_fail

    /* 切 32 位保护模式, 先落到本块内的 32 位代码 */
    lgdt    gdt_ptr
    movl    %cr0, %eax
    orl     $0x1, %eax
    movl    %eax, %cr0
    ljmp    $0x08, $prot32

disk_fail:
    mov     $0xB800, %ax
    mov     %ax, %es
    movw    $0x0F45, %es:0xA0     /* 屏幕第二行 'E' = 读盘失败 */
1:  hlt
    jmp     1b

.code32
prot32:
    movw    $0x10, %ax
    movw    %ax, %ds
    movw    %ax, %es
    movw    %ax, %ss
    movl    $0x00007E00, %eax
    jmp     *%eax

.align 8
dap:
    .byte   0x10, 0x00
dap_count:
    .word   0
    .word   0x0000                /* offset */
dap_seg:
    .word   STAGE2_SEG            /* segment */
dap_lba:
    .quad   0

gdt:
    .quad   0x0000000000000000
    .quad   0x00CF9A000000FFFF
    .quad   0x00CF92000000FFFF
gdt_end:
gdt_ptr:
    .word   gdt_end - gdt - 1
    .long   gdt

.org 2048
