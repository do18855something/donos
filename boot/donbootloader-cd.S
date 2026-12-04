/* donbootloader-cd —— 从 ISO 内嵌的 dng 启动 DONOS (El Torito no-emulation)
 *
 * boot image = [loader 2048 B][donos.dng]，BIOS 整体加载到 0x7C00:
 *   0x7C00  loader
 *   0x8400  dng 头 ("DNG1") + 段表
 *   0x8C00  kernel（链接地址就是 0x8C00，无需搬运）
 * loader 只做: 校验 magic -> 写半挂载表 -> 开 A20 -> 切保护模式 -> 跳 0x8C00。
 */

.set DNG_BASE, 0x8400
.set KERNEL_ENTRY, 0x8C00

.code16
.section .text
.global _start
_start:
    cli
    xor     %ax, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %ss
    mov     $0x7C00, %sp

    /* A20 (内核在 0x8C00, 但后面 bss/栈要过 1MB, 先开好) */
    inb     $0x92, %al
    or      $0x02, %al
    and     $0xFE, %al
    outb    %al, $0x92

    cmpl    $0x31474E44, DNG_BASE       /* "DNG1" */
    jne     fail

    /* ---- 半挂载表 -> 0x4000 ---- */
    mov     $0x0400, %ax
    mov     %ax, %es
    movw    $0x4E4D, %ax
    mov     %ax, %es:0
    movw    $0x3154, %ax
    mov     %ax, %es:2
    movw    $0, %ax
    mov     %ax, %es:4
    movw    0x8410, %ax                 /* section count */
    mov     %ax, %es:8
    mov     $0x8500, %si
    mov     $0x000C, %di
    mov     0x8410, %cx
    cmp     $8, %cx
    jbe     1f
    mov     $8, %cx
1:  shl     $3, %cx
    jz      mnt_done
    rep     movsw
mnt_done:

    cli
    lgdt    gdt_ptr
    movl    %cr0, %eax
    orl     $0x1, %eax
    movl    %eax, %cr0
    .byte   0x66, 0xEA
    .long   KERNEL_ENTRY
    .word   0x0008

fail:
    mov     $0xB800, %ax
    mov     %ax, %es
    movw    $0x0F45, %es:0xA0
1:  hlt
    jmp     1b

gdt:
    .quad   0x0000000000000000
    .quad   0x00CF9A000000FFFF
    .quad   0x00CF92000000FFFF
gdt_end:
gdt_ptr:
    .word   gdt_end - gdt - 1
    .long   gdt

.org 2048
