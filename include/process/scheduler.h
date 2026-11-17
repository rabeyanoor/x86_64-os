#pragma once

#include <stdint.h>

struct process;

enum thread_state {
    THREAD_NEW, THREAD_READY, THREAD_RUNNING, THREAD_BLOCKED, THREAD_SLEEPING, THREAD_TERMINATED
};

#include <uapi/abi.h>

#define SCHED_POLICIES 5

#define PRIORITY_LEVELS 8
#define MLFQ_LEVELS     3
#define DEFAULT_QUANTUM_MS 10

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
    int priority;
    int level;
    uint64_t slice_used;
    uint64_t burst;
    uint64_t burst_estimate;
    uint64_t created;
    uint64_t first_run;
    uint64_t ready_since;
    uint64_t queued_at;
    uint64_t wait_ticks;
    int has_run;
    struct mutex_s *waiting_on;
    int tid;
    int idle;
    uint64_t fs_base;
};

struct sched_stats {
    int policy;
    uint64_t quantum_ms;
    uint64_t switches;
    uint64_t threads;
    uint64_t total_ticks;
    uint64_t idle_ticks;
    uint64_t completed;
    uint64_t avg_wait_ms;
    uint64_t avg_turnaround_ms;
    uint64_t avg_response_ms;
};

typedef void (*thread_fn)(void *arg);

#define AP_HZ 100

struct cpu;
struct regs;

void sched_init(void);
struct thread *sched_add_cpu(struct cpu *c);
void sched_idle_loop(void);
void sched_tick_cpu(struct regs *r);
struct thread *thread_create(const char *name, thread_fn fn, void *arg);
struct thread *thread_create_ex(const char *name, thread_fn fn, void *arg, struct process *proc);
__attribute__((noreturn)) void thread_exit(void);
struct thread *thread_current(void);
void schedule(void);
void yield(void);
void sleep(uint64_t ms);
void sched_wake_idle(void);
void thread_block(void);
void thread_unblock(struct thread *t);
void thread_wake(struct thread *t);

void sched_enqueue(struct thread *t);
void thread_free(struct thread *t);
void context_init(struct thread *t, thread_fn fn, void *arg);
void context_switch(struct thread *prev, struct thread *next);
void thread_set_fs(struct thread *t, uint64_t base);

int sched_set_policy(int policy, uint64_t quantum_ms);
const char *sched_policy_name(int policy);
void sched_get_stats(struct sched_stats *out);
void sched_account_exit(struct thread *t);
