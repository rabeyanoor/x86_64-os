#pragma once

#include <stdint.h>

struct syscall_frame {
    uint64_t rax, rdi, rsi, rdx, r10, r8, r9;
    uint64_t r15, r14, r13, r12, rbx, rbp;
    uint64_t r11, rcx, rsp;
};

void syscall_init(void);
void syscall_set_kernel_stack(uint64_t rsp);
__attribute__((noreturn)) void enter_user(uint64_t rip, uint64_t rsp, uint64_t arg0, uint64_t arg1);
