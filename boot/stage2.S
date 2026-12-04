/* DONOS stage2: 实模式读内核到 0x20000 并跳转 (突破了 446 字节 MBR 的读取限制) */
.code16
.section .text
.global stage2_start
stage2_start:
    cli
    xor     %ax, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %ss
    mov     $0x7C00, %sp
    sti

    /* 打开 A20 */
    inb     $0x92, %al
    or      $0x02, %al
    and     $0xFE, %al
    outb    %al, $0x92

    /* 读内核: 8 段 x 64 扇区 = 512 扇区 (256 KiB) -> 0x20000 */
    mov     $8, %bp
    mov     $0x07E0, %ax
read_loop:
    mov     %ax, dap_seg
    movw    $64, dap_count
    movl    kernel_lba, %edx
    movl    %edx, dap_lba
    mov     $dap, %si
    mov     $0x42, %ah
    mov     boot_drive, %dl
    int     $0x13
    jc      fail
    addl    $64, kernel_lba
    add     $0x1000, %ax
    dec     %bp
    jnz     read_loop

    /* 跳到内核入口 (0x20000) */
    ljmp    $0x07E0, $0x0000

fail:
    mov     $0xB800, %ax
    mov     %ax, %es
    movb    $'E', %es:(0)
    movb    $0x4F, %es:(1)
1:  hlt
    jmp     1b

boot_drive: .byte 0
kernel_lba: .long 80
dap:
    .byte   0x10, 0x00
dap_count:
    .word   0
    .word   0x0000
dap_seg:
    .word   0x07E0
dap_lba:
    .quad   0
