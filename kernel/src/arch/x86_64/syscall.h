#pragma once

#include <stdint.h>

struct syscall_frame {
    uint64_t rax, rdi, rsi, rdx, r10, r8, r9;
    uint64_t r15, r14, r13, r12, rbx, rbp;
    uint64_t r11, rcx, rsp;
};

#define KERNEL_VERSION "0.9.0"

struct sys_info {
    char version[16];
    uint64_t uptime_ms;
    uint64_t total_kb, free_kb, heap_kb, fs_kb;
    uint64_t switches, threads, processes, quantum_ms;
    uint64_t disk_total_kb, disk_free_kb;
};

struct proc_info {
    int pid, ppid;
    char name[32];
    int state;
    int priority;
    uint64_t cpu_ms;
};

void syscall_init(void);
void syscall_set_kernel_stack(uint64_t rsp);
__attribute__((noreturn)) void enter_user(uint64_t rip, uint64_t rsp, uint64_t arg0, uint64_t arg1);
