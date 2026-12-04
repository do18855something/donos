/* DONOS all-stage v1.0: 独立分区里的完整引导器
   支持 MBR + GPT 分区表, 串口调试输出, 512 扇区内核读取 */
.code16
.section .text
.global allstage_start
allstage_start:
    cli
    xor     %ax, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %ss
    mov     $0x7C00, %sp
    sti

    /* 串口初始化 (COM1, 115200 8N1) */
    mov     $0x3F8, %dx
    mov     $0x00, %al
    out     %al, %dx            /* 关中断 */
    inc     %dx
    mov     $0x01, %al
    out     %al, %dx            /* 波特率低 */
    mov     $0x00, %al
    out     %al, %dx
    mov     $0x03, %al
    out     %al, %dx            /* 8N1 */

    /* 打印 'A' 表示 stage 运行 */
    mov     $0x3F8, %dx
    mov     $'A', %al
    out     %al, %dx

    /* A20 */
    inb     $0x92, %al
    or      $0x02, %al
    outb    %al, $0x92

    /* 读 MBR 分区表 (已在 0x7C00) */
    mov     $0x7DBE, %di
    mov     $4, %cx
find_mbr:
    cmpb    $0xDA, 4(%di)
    je      found_mbr
    add     $16, %di
    loop    find_mbr
    jmp     find_gpt

found_mbr:
    movl    8(%di), %eax
    jmp     read_kernel

find_gpt:
    /* GPT: 读 LBA 1 到 0x50000, LBA 2 到 0x52000 */
    mov     $0x5000, %ax
    mov     %ax, dap_seg
    movw    $1, dap_count
    movl    $1, dap_lba
    movl    $0, dap_lba+4
    mov     $dap, %si
    mov     $0x42, %ah
    mov     boot_drive, %dl
    int     $0x13
    jc      fail
    mov     $0x5200, %ax
    mov     %ax, dap_seg
    movw    $1, dap_count
    movl    $2, dap_lba
    movl    $0, dap_lba+4
    mov     $dap, %si
    mov     $0x42, %ah
    mov     boot_drive, %dl
    int     $0x13
    jc      fail
    pushw   %es
    movw    $0x5200, %ax
    movw    %ax, %es
    movl    %es:0x20, %eax
    popw    %es

read_kernel:
    movl    %eax, sys_lba
    mov     $8, %bp             /* 8 段 x 64 = 512 扇区 */
    movw    $0x2000, %si
    movl    $0, %ecx
1:
    mov     %si, dap_seg
    movw    $64, dap_count
    movl    sys_lba, %edx
    addl    %ecx, %edx
    movl    %edx, dap_lba
    push    %si
    mov     $dap, %si
    mov     $0x42, %ah
    mov     boot_drive, %dl
    int     $0x13
    pop     %si
    jc      fail
    addl    $64, %ecx
    add     $0x800, %si
    dec     %bp
    jnz     1b

    /* 切保护模式 */
    lgdt    gdt_desc
    movl    %cr0, %eax
    orl     $0x01, %eax
    movl    %eax, %cr0
    .byte   0x66, 0xEA
    .long   1f
    .word   0x0008
1:
    .code32
    mov     $0x10, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %fs
    mov     %ax, %gs
    mov     %ax, %ss
    movl    $0x7C00, %esp
    jmp     0x20000

fail:
    mov     $0x3F8, %dx
    mov     $'F', %al
    out     %al, %dx
2:  hlt
    jmp     2b

boot_drive: .byte 0
sys_lba:    .long 0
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
