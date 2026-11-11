#pragma once

#include <stdint.h>

struct process;

enum thread_state { THREAD_READY, THREAD_RUNNING, THREAD_SLEEPING, THREAD_BLOCKED, THREAD_DEAD };

struct thread {
    uint64_t rsp;
    uint64_t id;
    enum thread_state state;
    char name[32];
    void *stack;
    uint64_t stack_top;
    uint64_t wake_tick;
    struct thread *next;
    struct thread *wait_next;
    struct process *proc;
    uint64_t ticks;
    void *fpu;
};

typedef void (*thread_fn)(void *arg);

void sched_init(void);
struct thread *thread_create(const char *name, thread_fn fn, void *arg);
struct thread *thread_create_ex(const char *name, thread_fn fn, void *arg, struct process *proc);
__attribute__((noreturn)) void thread_exit(void);
struct thread *thread_current(void);
void schedule(void);
void yield(void);
void sleep(uint64_t ms);
void thread_block(void);
void thread_unblock(struct thread *t);
void sched_stats(uint64_t *switches, uint64_t *threads, uint64_t *quantum_ms);
