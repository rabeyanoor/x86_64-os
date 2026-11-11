bits 64

section .bss
global syscall_kernel_rsp
syscall_kernel_rsp: resq 1
syscall_user_rsp:   resq 1

section .text
extern syscall_dispatch

%macro RESTORE_AND_SYSRET 0
    pop rax
    pop rdi
    pop rsi
    pop rdx
    pop r10
    pop r8
    pop r9
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    pop r11
    pop rcx
    pop rsp
    o64 sysret
%endmacro

global syscall_entry
syscall_entry:
    mov [rel syscall_user_rsp], rsp
    mov rsp, [rel syscall_kernel_rsp]
    push qword [rel syscall_user_rsp]
    push rcx
    push r11
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    push r9
    push r8
    push r10
    push rdx
    push rsi
    push rdi
    push rax
    mov rdi, rsp
    sti
    call syscall_dispatch
    cli
    RESTORE_AND_SYSRET

global fork_return
fork_return:
    cli
    mov rsp, rdi
    RESTORE_AND_SYSRET

global enter_user
enter_user:
    cli
    push qword 0x1B
    push rsi
    push qword 0x202
    push qword 0x23
    push rdi
    mov rdi, rdx
    mov rsi, rcx
    xor eax, eax
    xor ebx, ebx
    xor ecx, ecx
    xor edx, edx
    xor ebp, ebp
    xor r8d, r8d
    xor r9d, r9d
    xor r10d, r10d
    xor r11d, r11d
    xor r12d, r12d
    xor r13d, r13d
    xor r14d, r14d
    xor r15d, r15d
    iretq

section .note.GNU-stack noalloc noexec nowrite progbits
