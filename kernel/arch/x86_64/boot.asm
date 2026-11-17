bits 64

section .bss
align 16
boot_stack:
    resb 65536
boot_stack_top:

section .text
global _start
extern kmain
extern __stack_chk_guard
_start:
    cli
    lea rsp, [rel boot_stack_top]
    xor ebp, ebp
    rdtsc
    shl rdx, 32
    or rax, rdx
    xor [rel __stack_chk_guard], rax
    call kmain
.halt:
    cli
    hlt
    jmp .halt

global ap_start
extern ap_main
ap_start:
    cli
    mov rax, [rdi + 24]
    mov rsp, [rax + 8]
    xor ebp, ebp
    call ap_main
.ap_halt:
    cli
    hlt
    jmp .ap_halt

global gdt_load
gdt_load:
    lgdt [rdi]
    mov ds, dx
    mov es, dx
    mov ss, dx
    xor eax, eax
    mov fs, ax
    mov gs, ax
    pop rax
    push rsi
    push rax
    o64 retf

section .note.GNU-stack noalloc noexec nowrite progbits
