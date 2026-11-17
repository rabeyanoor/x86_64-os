bits 64

section .text
global _start
extern main
extern exit
extern __stack_chk_guard
_start:
    xor ebp, ebp
    mov r12, rdi
    rdtsc
    shl rdx, 32
    or rax, rdx
    xor [rel __stack_chk_guard], rax
    mov rdi, r12
    and rsp, -16
    call main
    mov edi, eax
    call exit
    ud2

global __restore_rt
__restore_rt:
    mov eax, 69
    syscall
    ud2

section .note.x86os note alloc noexec nowrite align=4
    dd 10, 4, 1
    db "x86_64-os", 0, 0, 0
    dd 1

section .note.GNU-stack noalloc noexec nowrite progbits
