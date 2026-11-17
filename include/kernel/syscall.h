#pragma once

#include <stdint.h>
#include <uapi/abi.h>

struct syscall_frame {
    uint64_t rax, rdi, rsi, rdx, r10, r8, r9;
    uint64_t r15, r14, r13, r12, rbx, rbp;
    uint64_t r11, rcx, rsp;
};

#define KERNEL_VERSION "1.13.0"

typedef int64_t (*syscall_fn)(struct syscall_frame *f);
extern const syscall_fn syscall_table[SYS_COUNT];

void syscall_init(void);
void syscall_set_kernel_stack(uint64_t rsp);
void syscall_cpu_init(void);
uint64_t syscall_count(void);
int64_t linux_syscall(struct syscall_frame *f);
__attribute__((noreturn)) void enter_user(uint64_t rip, uint64_t rsp, uint64_t arg0, uint64_t arg1);

int user_check(uint64_t addr, uint64_t len, int write);
int user_string(uint64_t addr, char *out, uint64_t max);
int copy_to_user(uint64_t dst, const void *src, uint64_t n);
int copy_from_user(void *dst, uint64_t src, uint64_t n);
