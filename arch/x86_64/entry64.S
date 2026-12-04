/* DONOS x86_64 内核入口 (64 位, 链接在 0x20000 之后) */

.section .text.boot64, "ax"
.code64
.global _start64
_start64:
    movq $stack_top64, %rsp
    xorq %rbp, %rbp

    /* 清 .bss (页表在 .ptables 里, 不会被清) */
    leaq __bss_start(%rip), %rdi
    leaq __bss_end(%rip), %rcx
    subq %rdi, %rcx
    xorl %eax, %eax
    rep stosb

    xorl %edi, %edi
    xorl %esi, %esi
    call kmain

1:
    cli
    hlt
    jmp 1b

/* UEFI 直接入口: 不清 bss (UEFI 的数据可能在低内存, 不能被清零) */
.section .text.boot64, "ax"
.code64
.global _start64_nobss
_start64_nobss:
    /* 串口标记 'X': 确认跳转到了这里 */
    movw $0x3F8, %dx
    movb $'X', %al
    outb %al, %dx
    movq $0x7C00, %rsp          /* 用 UEFI 页表已映射的低内存栈 */
    xorq %rbp, %rbp
    xorl %edi, %edi
    xorl %esi, %esi
    call kmain
2:
    cli
    hlt
    jmp 2b

.section .bss
.align 16
stack_bottom64:
    .skip 131072
stack_top64:
