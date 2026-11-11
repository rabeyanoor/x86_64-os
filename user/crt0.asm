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

section .note.GNU-stack noalloc noexec nowrite progbits
