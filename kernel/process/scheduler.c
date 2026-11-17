#include <process/scheduler.h>
#include <process/process.h>
#include <arch/io.h>
#include <arch/idt.h>
#include <arch/cpu.h>
#include <drivers/timer.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <kernel/printk.h>
#include <arch/smp.h>

#define MLFQ_BOOST_MS 1000
#define AGING_MS      500

#define current (this_cpu()->current)
#define idle_thread (this_cpu()->idle)
#define zombie (this_cpu()->zombie)
#define AP_TICKS (PIT_HZ / AP_HZ)

static int started;
static int policy = SCHED_RR;
static uint64_t quantum = DEFAULT_QUANTUM_MS * PIT_HZ / 1000;
static uint64_t switches, total_ticks, idle_ticks, last_boost;
static uint64_t completed, sum_wait, sum_turnaround, sum_response;

static const char *policy_names[SCHED_POLICIES] = {
    "FCFS", "SJF", "Priority", "Round Robin", "MLFQ",
};

const char *sched_policy_name(int p) {
    return p >= 0 && p < SCHED_POLICIES ? policy_names[p] : "?";
}

static struct thread *pick(uint64_t now);

void sched_idle_loop(void) {
    for (;;) {
        cli();
        if (pick(pit_ticks()))
            schedule();
        giant_unlock();
        asm volatile ("sti; hlt" ::: "memory");
        cli();
        giant_lock();
    }
}

static void idle(void *arg) {
    (void)arg;
    sched_idle_loop();
}

void sched_init(void) {
    struct thread *t = kzalloc(sizeof *t);
    t->id = 0;
    t->state = THREAD_RUNNING;
    t->has_run = 1;
    strcpy(t->name, "kmain");
    t->fpu = fpu_alloc_state();
    t->next = t;
    current = t;
    idle_thread = thread_create("idle", idle, 0);
    idle_thread->idle = 1;
    started = 1;
    kprintf("[OK] Scheduler: %s, %lu ms quantum\n", policy_names[policy], quantum * 1000 / PIT_HZ);
}

void sched_enqueue(struct thread *t) {
    uint64_t flags = irq_save();
    t->state = THREAD_READY;
    t->ready_since = t->queued_at = pit_ticks();
    t->next = current->next;
    current->next = t;
    irq_restore(flags);
    if (t->proc)
        smp_kick();
}

struct thread *sched_add_cpu(struct cpu *c) {
    struct thread *t = kzalloc(sizeof *t);
    if (!t)
        panic("sched_add_cpu: out of memory");
    t->id = 0;
    t->state = THREAD_RUNNING;
    t->has_run = 1;
    t->idle = 1;
    ksnprintf(t->name, sizeof t->name, "idle%d", c->index);
    t->fpu = fpu_alloc_state();
    struct thread *anchor = cpu_get(0)->idle;
    t->next = anchor->next;
    anchor->next = t;
    current = t;
    idle_thread = t;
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
        thread_free(zombie);
        zombie = 0;
    }
}

static int effective_priority(struct thread *t, uint64_t now) {
    int boost = (int)((now - t->ready_since) * 1000 / PIT_HZ / AGING_MS);
    int p = t->priority - boost;
    return p < 0 ? 0 : p;
}

static int better(struct thread *a, struct thread *b, uint64_t now) {
    if (!b)
        return 1;
    int ka = a->proc == 0, kb = b->proc == 0;
    if (ka != kb)
        return ka;
    if (!ka) {
        switch (policy) {
        case SCHED_SJF:
            if (a->burst_estimate != b->burst_estimate)
                return a->burst_estimate < b->burst_estimate;
            break;
        case SCHED_PRIORITY: {
            int pa = effective_priority(a, now), pb = effective_priority(b, now);
            if (pa != pb)
                return pa < pb;
            break;
        }
        case SCHED_MLFQ:
            if (a->level != b->level)
                return a->level < b->level;
            break;
        }
    }
    return a->ready_since < b->ready_since;
}

static int runnable_here(struct thread *t, struct cpu *c) {
    if (t->idle)
        return 0;
    if (!t->proc)
        return c->index == 0;
    return !t->proc->cpu || t->proc->cpu == c->index + 1;
}

static struct thread *pick(uint64_t now) {
    struct cpu *c = this_cpu();
    struct thread *best = 0;
    struct thread *t = current;
    do {
        t = t->next;
        if (t->state == THREAD_SLEEPING && t->wake_tick <= now) {
            t->state = THREAD_READY;
            t->ready_since = t->queued_at = t->wake_tick;
        }
        if (t->state == THREAD_READY && runnable_here(t, c) && better(t, best, now))
            best = t;
    } while (t != current);
    return best;
}

static uint64_t slice_for(struct thread *t) {
    if (policy == SCHED_MLFQ && t->proc)
        return quantum << t->level;
    return quantum;
}

void schedule(void) {
    if (!started)
        return;
    uint64_t now = pit_ticks();
    struct thread *prev = current;
    int still_running = prev->state == THREAD_RUNNING;

    if (still_running && prev != idle_thread) {
        prev->state = THREAD_READY;
        prev->queued_at = now;
        if (!(prev->proc && (policy == SCHED_FCFS || policy == SCHED_SJF)))
            prev->ready_since = now;
    }
    struct thread *next = pick(now);
    if (!next)
        next = still_running && prev != idle_thread ? prev : idle_thread;

    if (!still_running && prev->proc) {
        prev->burst_estimate = (prev->burst_estimate + prev->burst * 1000 / PIT_HZ) / 2;
        prev->burst = 0;
    }
    prev->slice_used = 0;
    if (next == prev) {
        prev->state = THREAD_RUNNING;
        return;
    }
    if (next->state == THREAD_READY)
        next->wait_ticks += now - next->queued_at;
    if (!next->has_run) {
        next->has_run = 1;
        next->first_run = now;
    }
    next->state = THREAD_RUNNING;
    next->slice_used = 0;
    struct cpu *c = this_cpu();
    if (prev->proc && prev->proc != next->proc && prev->proc->cpu == c->index + 1)
        prev->proc->cpu = 0;
    if (next->proc)
        next->proc->cpu = c->index + 1;
    current = next;
    switches++;
    context_switch(prev, next);
    reap();
}

static int must_preempt(uint64_t now) {
    struct thread *best = pick(now);
    if (!best)
        return 0;
    if (current == idle_thread)
        return 1;
    if (!current->proc)
        return current->slice_used >= quantum;
    if (!best->proc)
        return 1;
    switch (policy) {
    case SCHED_FCFS:
    case SCHED_SJF:
        return 0;
    case SCHED_PRIORITY: {
        int mine = current->priority, theirs = effective_priority(best, now);
        return theirs < mine || (theirs == mine && current->slice_used >= quantum);
    }
    case SCHED_MLFQ:
        if (current->slice_used >= slice_for(current)) {
            if (current->level < MLFQ_LEVELS - 1)
                current->level++;
            return 1;
        }
        return best->level < current->level;
    default:
        return current->slice_used >= quantum;
    }
}

static void tick(uint64_t n) {
    if (!started || !current)
        return;
    uint64_t now = pit_ticks();
    struct cpu *c = this_cpu();
    if (c->index == 0) {
        total_ticks++;
        if (current == idle_thread)
            idle_ticks++;
    }
    if (current == idle_thread)
        c->idle_ticks += n;
    else
        c->busy_ticks += n;
    current->ticks += n;
    current->slice_used += n;
    current->burst += n;
    if (policy == SCHED_MLFQ && (now - last_boost) * 1000 / PIT_HZ >= MLFQ_BOOST_MS) {
        last_boost = now;
        struct thread *t = current;
        do {
            t->level = 0;
            t = t->next;
        } while (t != current);
    }
    if (must_preempt(now))
        schedule();
}

void sched_tick(struct regs *r) {
    (void)r;
    tick(1);
}

void sched_tick_cpu(struct regs *r) {
    (void)r;
    tick(AP_TICKS);
}

void sched_wake_idle(void) {
    if (started && current == idle_thread && pick(pit_ticks()))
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
    if (t->state == THREAD_BLOCKED) {
        t->state = THREAD_READY;
        t->ready_since = t->queued_at = pit_ticks();
        if (t->proc)
            smp_kick();
    }
    irq_restore(flags);
}

void thread_wake(struct thread *t) {
    uint64_t flags = irq_save();
    if (t->state == THREAD_SLEEPING || t->state == THREAD_BLOCKED) {
        t->state = THREAD_READY;
        t->ready_since = t->queued_at = pit_ticks();
        if (t->proc)
            smp_kick();
    }
    irq_restore(flags);
}

void thread_exit(void) {
    cli();
    reap();
    current->state = THREAD_TERMINATED;
    zombie = current;
    schedule();
    panic("thread_exit: dead thread was scheduled");
}

void sched_account_exit(struct thread *t) {
    uint64_t flags = irq_save();
    uint64_t now = pit_ticks();
    completed++;
    sum_wait += t->wait_ticks;
    sum_turnaround += now - t->created;
    sum_response += (t->has_run ? t->first_run : now) - t->created;
    irq_restore(flags);
}

int sched_set_policy(int p, uint64_t quantum_ms) {
    if (p < 0 || p >= SCHED_POLICIES || quantum_ms > 1000)
        return -1;
    uint64_t flags = irq_save();
    policy = p;
    if (quantum_ms)
        quantum = quantum_ms * PIT_HZ / 1000 ? quantum_ms * PIT_HZ / 1000 : 1;
    struct thread *t = current;
    do {
        t->level = 0;
        t = t->next;
    } while (t != current);
    completed = sum_wait = sum_turnaround = sum_response = 0;
    irq_restore(flags);
    return 0;
}

void sched_get_stats(struct sched_stats *s) {
    uint64_t flags = irq_save();
    uint64_t n = 0;
    struct thread *t = current;
    do {
        n++;
        t = t->next;
    } while (t != current);
    uint64_t ms = 1000 / PIT_HZ;
    s->policy = policy;
    s->quantum_ms = quantum * ms;
    s->switches = switches;
    s->threads = n;
    s->total_ticks = total_ticks;
    s->idle_ticks = idle_ticks;
    s->completed = completed;
    s->avg_wait_ms = completed ? sum_wait * ms / completed : 0;
    s->avg_turnaround_ms = completed ? sum_turnaround * ms / completed : 0;
    s->avg_response_ms = completed ? sum_response * ms / completed : 0;
    irq_restore(flags);
}
