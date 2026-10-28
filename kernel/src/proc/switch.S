.section .text
.global switch_context
switch_context:
    push %rbx
    push %rbp
    push %r12
    push %r13
    push %r14
    push %r15
    mov %rsp, (%rdi)
    mov %rsi, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbp
    pop %rbx
    ret

.global thread_trampoline
thread_trampoline:
    sti
    mov %r13, %rdi
    call *%r12
    call thread_exit
    ud2

.section .note.GNU-stack, "", @progbits
