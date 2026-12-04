/* DONOS x86_64 stage2 前半: 32 位保护模式引导
   由引导扇区加载到 0x20000 并跳入; 建立恒等页表后切长模式, 转到 _start64 */

.set STAGE2_BASE, 0x20000

.section .text.boot32, "ax"
.code32
.global _start32
_start32:
    cli
    /* 引导扇区进入时 DS/ES/SS 还是实模式段值, 先装载 flat 段与自己的 GDT */
    lgdt gdt64_ptr32
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs
    movl $stack_top32, %esp
    xorl %ebp, %ebp
    movw $0x0F53, 0xB8008      /* 调试: 'S' stage2 开始执行 */

    /* 清 .bss (页表/栈在这里) */
    movl $__bss_start, %edi
    movl $__bss_end, %ecx
    subl %edi, %ecx
    xorl %eax, %eax
    rep stosb

    /* PML4[0] -> PDPT */
    movl $pdpt32, %eax
    orl $0x03, %eax
    movl %eax, pml4_32
    movl $0, pml4_32+4

    /* PDPT[0..63] -> 64 个页目录 (覆盖 0..64 GiB) */
    movl $pdpt32, %edi
    movl $pd32, %eax
    orl $0x03, %eax
    movl $64, %ecx
1:
    movl %eax, (%edi)
    movl $0, 4(%edi)
    addl $0x1000, %eax
    addl $8, %edi
    loop 1b

    /* 32768 个 2 MiB 页: 0 .. 64 GiB (40 位物理地址用 edx:ebx 处理) */
    movl $pd32, %edi
    xorl %ebx, %ebx
    xorl %edx, %edx
    movl $32768, %ecx
2:
    movl %ebx, %eax
    orl $0x00000083, %eax
    movl %eax, (%edi)
    movl %edx, 4(%edi)
    addl $0x00200000, %ebx
    adcl $0, %edx
    addl $8, %edi
    loop 2b

    movl $pml4_32, %eax
    movl %eax, %cr3

    movl %cr4, %eax
    orl $(1 << 5), %eax              /* CR4.PAE */
    movl %eax, %cr4

    movl $0xC0000080, %ecx
    rdmsr
    orl $(1 << 8), %eax              /* EFER.LME */
    wrmsr

    movl %cr0, %eax
    orl $0x80000001, %eax            /* CR0.PG | CR0.PE */
    movl %eax, %cr0

    lgdt gdt64_ptr32
    ljmp $0x08, $long_entry

.code64
long_entry:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movl $_start64, %eax
    jmp *%rax

.section .rodata
.align 16
gdt64:
    .quad 0x0000000000000000
    .quad 0x00209A0000000000          /* 0x08: 64 位代码段 */
    .quad 0x0000920000000000          /* 0x10: 数据段 */
gdt64_ptr32:
    .word gdt64_ptr32 - gdt64 - 1
    .long gdt64

.section .ptables, "aw", @nobits
.align 4096
pml4_32:
    .skip 4096
pdpt32:
    .skip 4096
pd32:
    .skip 262144            /* 64 个页目录 = 64 * 4 KiB */

.section .bss
.align 16
stack_bottom32:
    .skip 16384
stack_top32:
