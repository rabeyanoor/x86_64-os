.section .text
.global gdt_load
gdt_load:
    lgdt (%rdi)
    mov %dx, %ds
    mov %dx, %es
    mov %dx, %ss
    xor %eax, %eax
    mov %ax, %fs
    mov %ax, %gs
    pop %rax
    push %rsi
    push %rax
    lretq

.section .note.GNU-stack, "", @progbits
