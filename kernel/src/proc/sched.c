#include <proc/sched.h>
#include <arch/x86_64/io.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/gdt.h>
#include <drivers/pit.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <lib/kprintf.h>
#include <mm/vmm.h>
#include <proc/process.h>
#include <arch/x86_64/syscall.h>
#include <arch/x86_64/fpu.h>

#define STACK_SIZE (16 * 1024)
#define SLICE_TICKS 2

extern void switch_context(uint64_t *old_rsp, uint64_t new_rsp);
extern void thread_trampoline(void);

static struct thread *current;
static struct thread *idle_thread;
static struct thread *zombie;
static uint64_t next_id;
static uint64_t slice_left = SLICE_TICKS;
static int started;
static uint64_t switches;

static void idle(void *arg) {
    (void)arg;
    for (;;)
        hlt();
}

void sched_init(void) {
    struct thread *t = kzalloc(sizeof *t);
    t->id = next_id++;
    t->state = THREAD_RUNNING;
    strcpy(t->name, "kmain");
    t->fpu = fpu_alloc_state();
    t->next = t;
    current = t;
    idle_thread = thread_create("idle", idle, 0);
    started = 1;
    kprintf("[OK] Scheduler: Round Robin, %d ms quantum\n", SLICE_TICKS * 1000 / PIT_HZ);
}

struct thread *thread_create(const char *name, thread_fn fn, void *arg) {
    return thread_create_ex(name, fn, arg, 0);
}

struct thread *thread_create_ex(const char *name, thread_fn fn, void *arg, struct process *proc) {
    struct thread *t = kzalloc(sizeof *t);
    t->stack = kmalloc(STACK_SIZE);
    t->fpu = fpu_alloc_state();
    if (!t || !t->stack || !t->fpu)
        panic("thread_create: out of memory");
    t->stack_top = ((uint64_t)t->stack + STACK_SIZE) & ~0xFULL;
    t->id = next_id++;
    strncpy(t->name, name, sizeof t->name - 1);
    t->proc = proc;

    uint64_t *sp = (uint64_t *)t->stack_top;
    *--sp = (uint64_t)thread_trampoline;
    *--sp = 0;
    *--sp = 0;
    *--sp = (uint64_t)fn;
    *--sp = (uint64_t)arg;
    *--sp = 0;
    *--sp = 0;
    t->rsp = (uint64_t)sp;

    uint64_t flags = irq_save();
    t->state = THREAD_READY;
    t->next = current->next;
    current->next = t;
    irq_restore(flags);
    return t;
}

struct thread *thread_current(void) {
    return current;
}

static void reap(void) {
    if (zombie && zombie != current) {
        struct thread *p = current;
        while (p->next != zombie)
            p = p->next;
        p->next = zombie->next;
        kfree(zombie->stack);
        fpu_free_state(zombie->fpu);
        kfree(zombie);
        zombie = 0;
    }
}

void schedule(void) {
    if (!started)
        return;
    uint64_t now = pit_ticks();

    struct thread *next = 0;
    for (struct thread *t = current->next; ; t = t->next) {
        if (t->state == THREAD_SLEEPING && t->wake_tick <= now)
            t->state = THREAD_READY;
        if (t->state == THREAD_READY && t != idle_thread) {
            next = t;
            break;
        }
        if (t == current)
            break;
    }
    if (!next) {
        if (current->state == THREAD_RUNNING)
            next = current;
        else
            next = idle_thread;
    }

    slice_left = SLICE_TICKS;
    if (next == current)
        return;

    struct thread *prev = current;
    if (prev->state == THREAD_RUNNING)
        prev->state = THREAD_READY;
    next->state = THREAD_RUNNING;
    current = next;
    if (next->stack_top) {
        tss_set_kernel_stack(next->stack_top);
        syscall_set_kernel_stack(next->stack_top);
    }
    vmm_switch(next->proc ? next->proc->pml4 : vmm_kernel_pml4());
    switches++;
    fpu_save(prev->fpu);
    fpu_restore(next->fpu);
    switch_context(&prev->rsp, next->rsp);
    reap();
}

void sched_tick(struct regs *r) {
    (void)r;
    if (!started)
        return;
    current->ticks++;
    if (--slice_left == 0 || current == idle_thread)
        schedule();
}

void yield(void) {
    uint64_t flags = irq_save();
    schedule();
    irq_restore(flags);
}

void sleep(uint64_t ms) {
    uint64_t flags = irq_save();
    current->wake_tick = pit_ticks() + (ms * PIT_HZ + 999) / 1000;
    current->state = THREAD_SLEEPING;
    schedule();
    irq_restore(flags);
}

void thread_block(void) {
    current->state = THREAD_BLOCKED;
    schedule();
}

void thread_unblock(struct thread *t) {
    uint64_t flags = irq_save();
    if (t->state == THREAD_BLOCKED)
        t->state = THREAD_READY;
    irq_restore(flags);
}

void thread_exit(void) {
    cli();
    reap();
    current->state = THREAD_DEAD;
    zombie = current;
    schedule();
    panic("thread_exit: dead thread was scheduled");
}

void sched_stats(uint64_t *sw, uint64_t *threads, uint64_t *quantum_ms) {
    uint64_t flags = irq_save();
    uint64_t n = 0;
    struct thread *t = current;
    do {
        n++;
        t = t->next;
    } while (t != current);
    *sw = switches;
    *threads = n;
    *quantum_ms = SLICE_TICKS * 1000 / PIT_HZ;
    irq_restore(flags);
}
