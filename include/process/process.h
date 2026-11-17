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
#define MAX_UTHREADS 8
#define MAX_VMAS     32
#define MMAP_BASE    0x0000100000000000UL
#define MMAP_END     0x0000700000000000UL

struct vma {
    uint64_t start, end;
    uint32_t prot, flags;
};

struct uthread {
    struct thread *thread;
    int tid;
    int done;
    int code;
};

struct process {
    int pid;
    int ppid;
    int pgid;
    int sid;
    volatile int stopped;
    int stop_sig;
    int stop_report;
    int cont_report;
    int priority;
    uint32_t uid;
    uint32_t ruid;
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
    struct uthread uthreads[MAX_UTHREADS];
    int next_tid;
    int kill_code;
    struct vma vmas[MAX_VMAS];
    int nvmas;
    uint64_t sig_handler[NSIG];
    uint64_t sig_restorer;
    volatile uint32_t sig_pending;
    uint32_t sig_mask;
    volatile int cpu;
    int linux_abi;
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
int process_thread_create(uint64_t entry, uint64_t stack_top, uint64_t arg0, uint64_t arg1);
__attribute__((noreturn)) void process_thread_exit(int code);
int process_thread_join(int tid);
int process_threads(struct process *p);
struct process *process_first(void);
int process_setpgid(int pid, int pgid);
int process_getpgid(int pid);
int process_setsid(void);
int process_getsid(int pid);
int process_group_exists(int pgid, int sid, int live);
