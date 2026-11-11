#include <process/scheduler.h>
#include <drivers/timer.h>
#include <arch/cpu.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <kernel/printk.h>

#define STACK_SIZE (16 * 1024)

static uint64_t next_id = 1;

struct thread *thread_create(const char *name, thread_fn fn, void *arg) {
    return thread_create_ex(name, fn, arg, 0);
}

struct thread *thread_create_ex(const char *name, thread_fn fn, void *arg, struct process *proc) {
    struct thread *t = kzalloc(sizeof *t);
    if (!t)
        panic("thread_create: out of memory");
    t->stack = kmalloc(STACK_SIZE);
    t->fpu = fpu_alloc_state();
    if (!t->stack || !t->fpu)
        panic("thread_create: out of memory");
    t->stack_top = ((uint64_t)t->stack + STACK_SIZE) & ~0xFULL;
    t->id = next_id++;
    strncpy(t->name, name, sizeof t->name - 1);
    t->proc = proc;
    t->priority = proc ? 3 : 0;
    t->burst_estimate = 10;
    t->created = pit_ticks();
    t->state = THREAD_NEW;
    context_init(t, fn, arg);
    sched_enqueue(t);
    return t;
}

void thread_free(struct thread *t) {
    kfree(t->stack);
    fpu_free_state(t->fpu);
    kfree(t);
}
