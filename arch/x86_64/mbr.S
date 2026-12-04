/* DONOS x86_64 引导扇区 (512 字节, 软盘/硬盘 CHS 读取)
   LBA0 = 本扇区, LBA1 起 = stage2 (32 位引导 + 64 位内核), 加载到 0x20000
   TRACKS 由编译器 -D 传入: 每个磁道 18 扇区 * 512 = 9216 字节 */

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
    sti

    /* 复位磁盘 */
    xor     %dl, %dl
    mov     $0x00, %ah
    int     $0x13

    mov     $0x2000, %ax
    mov     %ax, %es
    xor     %bx, %bx
    mov     $1, %si                  /* 从 1 号磁道开始 (0 号磁道 = 本扇区) */

1:  mov     %si, %ax
    shr     $1, %ax
    mov     %al, %ch                 /* 柱面 */
    mov     %si, %ax
    and     $1, %ax
    mov     %al, %dh                 /* 磁头 */
    mov     $1, %cl                  /* 起始扇区 */
    xor     %dl, %dl
    mov     $0x02, %ah
    mov     $18, %al
    int     $0x13
    jc      2f

    mov     %es, %ax
    add     $576, %ax                /* 18*512/16 段落 */
    mov     %ax, %es
    inc     %si
    cmp     $(TRACKS + 1), %si
    jb      1b

    /* 切到 32 位保护模式, 远跳到 stage2 (0x20000) */
    cli
    lgdt    gdt_ptr
    movl    %cr0, %eax
    orl     $0x1, %eax
    movl    %eax, %cr0
    .byte   0x66, 0xEA
    .long   0x00020000
    .word   0x0008

2:  mov     $0xB800, %ax
    mov     %ax, %es
    movw    $0x0F45, %es:0            /* 读盘失败: 屏幕左上角显示 'E' */
3:  hlt
    jmp     3b

gdt:
    .quad   0x0000000000000000
    .quad   0x00CF9A000000FFFF        /* code32: base 0, limit 4G */
    .quad   0x00CF92000000FFFF        /* data32 */
gdt_end:
gdt_ptr:
    .word   gdt_end - gdt - 1
    .long   gdt

.org 510
.word 0xAA55
