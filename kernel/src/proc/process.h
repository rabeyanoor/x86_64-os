#pragma once

#include <stdint.h>
#include <fs/vfs.h>
#include <proc/sync.h>
#include <arch/x86_64/syscall.h>

#define MAX_FDS 16

struct process {
    int pid;
    int ppid;
    int priority;
    volatile int killed;
    char cwd[PATH_MAX];
    char name[32];
    uint64_t *pml4;
    uint64_t brk;
    uint64_t entry, user_rsp, argc, argv;
    struct file *fds[MAX_FDS];
    int exit_code;
    int exited;
    semaphore_t done;
    struct thread *thread;
    struct syscall_frame *fork_frame;
    struct process *next;
};

int process_spawn(const char *path, int argc, const char *const *argv);
int process_wait(int pid);
int process_fork(struct syscall_frame *f);
__attribute__((noreturn)) void process_exit(int code);
struct process *process_current(void);
int process_list(struct proc_info *out, int max);
int process_kill(int pid);
int process_count(void);
