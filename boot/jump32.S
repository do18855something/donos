/* UEFI trampoline: rdx = GDT 指针, rsi = 内核入口地址 */
.section .text
.global jump_stub
jump_stub:
    .code64
    lgdt (%rdx)
    pushq $0x08
    pushq %rsi
    retfq
