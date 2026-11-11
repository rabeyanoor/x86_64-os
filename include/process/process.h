#pragma once

#include <stdint.h>
#include <fs/vfs.h>
#include <sync/sync.h>
#include <kernel/syscall.h>

#define MAX_FDS      16
#define MAX_ARGS     16
#define STACK_TOP    0x00007FFFFFFFE000UL
#define STACK_MAX    (1024 * 1024)
#define STACK_EAGER  4

struct process {
    int pid;
    int ppid;
    int priority;
    uint32_t uid;
    volatile int killed;
    char cwd[PATH_MAX];
    char name[32];
    uint64_t *pml4;
    uint64_t heap_start, brk;
    uint64_t entry, user_rsp, argc, argv;
    struct file *fds[MAX_FDS];
    int exit_code;
    uint64_t cpu_ms;
    int exited;
    semaphore_t child_exit;
    struct thread *thread;
    struct syscall_frame *fork_frame;
    struct process *next;
};

int process_spawn(const char *path, int argc, const char *const *argv);
int process_spawn_as(const char *path, int argc, const char *const *argv, int uid, const char *cwd);
int process_execve(struct syscall_frame *f, const char *path, int argc, const char *const *argv);
int process_wait(int pid, int *status, int nohang);
int process_fork(struct syscall_frame *f);
__attribute__((noreturn)) void process_exit(int code);
struct process *process_current(void);
struct process *process_find(int pid);
int process_list(struct proc_info *out, int max);
int process_kill(int pid, uint32_t uid);
int process_set_priority(int pid, int priority, uint32_t uid);
int process_count(void);
