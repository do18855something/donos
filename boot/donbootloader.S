/* donbootloader —— DONOS MBR 引导器 (446 字节内)
   找 0xDA system 分区 -> EDD 读 128 扇区内核到 0x20000 -> 保护模式 -> 跳
   屏幕上打点: M=入口 P=找到分区 R=第一段读完 S=第二段读完 J=跳转 X=失败 */
.code16
.section .text
.global _start


.macro MARK ch, off
    pushw   %ax
    pushw   %es
    movw    $0xB800, %ax
    movw    %ax, %es
    movb    $\ch, %es:(\off)
    movb    $0x0F, %es:(\off+1)
    popw    %es
    popw    %ax
.endm

_start:
    cli
    xor     %ax, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %ss
    mov     $0x7C00, %sp
    mov     %dl, boot_drive
    MARK    'M', 0
    MARK    'L', 24
    call    beep

    /* A20 */
    inb     $0x92, %al
    or      $0x02, %al
    and     $0xFE, %al
    outb    %al, $0x92

    /* 扫描主分区表找 0xDA */
    mov     $0x7DBE, %di
    mov     $4, %cx
scan:
    cmpb    $0xDA, 4(%di)
    je      found
    add     $16, %di
    loop    scan
    jmp     fail
found:
    MARK    'P', 4
    movl    8(%di), %ebx           /* 内核起始 LBA */

    /* 第一段: 64 扇区 -> 0x2000:0 (物理 0x20000) */
    mov     $0x2000, %ax
    mov     %ax, dap_seg
    movw    $64, dap_count
    movl    %ebx, dap_lba
    mov     $dap, %si
    mov     $0x42, %ah
    mov     boot_drive, %dl
    int     $0x13
    jc      fail
    MARK    'R', 8
    MARK    '.', 28

    /* 第二段: 64 扇区 -> 0x2800:0 (物理 0x28000) */
    addl    $64, %ebx
    mov     $0x2800, %ax
    mov     %ax, dap_seg
    movw    $64, dap_count
    movl    %ebx, dap_lba
    mov     $dap, %si
    mov     $0x42, %ah
    mov     boot_drive, %dl
    int     $0x13
    jc      fail
    MARK    'S', 12
    MARK    '.', 32

    /* 切保护模式前打点(PE 置位后段基址变化, 不能再跑实模式代码) */
    MARK    'J', 16
    cli
    lgdt    gdt_desc
    movl    %cr0, %eax
    orl     $0x1, %eax
    movl    %eax, %cr0
    .byte   0x66, 0xEA
    .long   0x00020000
    .word   0x0008

fail:
    MARK    'X', 20
1:  hlt
    jmp     1b

/* 开机提示音: PC speaker 短鸣 */
beep:
    pushw   %ax
    pushw   %cx
    movb    $0xB6, %al
    outb    %al, $0x43
    movw    $0x0533, %ax
    outb    %al, $0x42
    movb    %ah, %al
    outb    %al, $0x42
    inb     $0x61, %al
    or      $0x03, %al
    outb    %al, $0x61
    movw    $0x8000, %cx
1:  loop    1b
    inb     $0x61, %al
    and     $0xFC, %al
    outb    %al, $0x61
    popw    %cx
    popw    %ax
    ret

.align 4
boot_drive: .byte 0
dap:
    .byte   0x10, 0x00
dap_count:
    .word   0
    .word   0x0000
dap_seg:
    .word   0x2000
dap_lba:
    .quad   0
gdt_desc:
    .word   gdt_end - gdt - 1
    .long   gdt
    .word   0
gdt:
    .quad   0
    .quad   0x00CF9A000000FFFF
    .quad   0x00CF92000000FFFF
gdt_end:

.org 446
