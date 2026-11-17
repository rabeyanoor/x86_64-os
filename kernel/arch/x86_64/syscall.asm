bits 64

section .text
extern syscall_dispatch
extern giant_lock
extern giant_unlock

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
    swapgs
    mov [gs:16], rsp
    mov rsp, [gs:8]
    push qword [gs:16]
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
    call giant_lock
    mov rdi, rsp
    sti
    call syscall_dispatch
    cli
    call giant_unlock
    swapgs
    RESTORE_AND_SYSRET

global fork_return
fork_return:
    cli
    mov rbx, rdi
    and rsp, -16
    call giant_unlock
    mov rsp, rbx
    swapgs
    RESTORE_AND_SYSRET

global enter_user
enter_user:
    cli
    mov r12, rdi
    mov r13, rsi
    mov r14, rdx
    mov r15, rcx
    and rsp, -16
    call giant_unlock
    mov rdi, r12
    mov rsi, r13
    mov rdx, r14
    mov rcx, r15
    swapgs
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
