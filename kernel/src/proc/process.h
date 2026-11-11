#pragma once

#include <stdint.h>
#include <fs/vfs.h>
#include <proc/sync.h>

#define MAX_FDS 16

struct process {
    int pid;
    char name[32];
    uint64_t *pml4;
    uint64_t brk;
    uint64_t entry, user_rsp, argc, argv;
    struct file *fds[MAX_FDS];
    int exit_code;
    int exited;
    semaphore_t done;
    struct thread *thread;
    struct process *next;
};

int process_spawn(const char *path, int argc, const char *const *argv);
int process_wait(int pid);
__attribute__((noreturn)) void process_exit(int code);
struct process *process_current(void);
