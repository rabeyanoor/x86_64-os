#include <sync/futex.h>
#include <process/process.h>
#include <process/scheduler.h>
#include <kernel/syscall.h>
#include <drivers/timer.h>
#include <mm/vmm.h>
#include <arch/io.h>
#include <uapi/minios.h>

struct waiter {
    struct thread *thread;
    uint64_t space, addr;
    int woken;
    struct waiter *next;
};

static struct waiter *waiters;

static int make_key(uint64_t uaddr, uint64_t *space, uint64_t *addr) {
    struct process *p = process_current();
    for (int i = 0; i < p->nvmas; i++) {
        struct vma *v = &p->vmas[i];
        if (uaddr >= v->start && uaddr < v->end && (v->flags & MAP_SHARED)) {
            *space = 0;
            *addr = vmm_translate(p->pml4, uaddr);
            return *addr ? 0 : -EFAULT;
        }
    }
    *space = (uint64_t)p->pml4;
    *addr = uaddr;
    return 0;
}

static void unlink_waiter(struct waiter *w) {
    for (struct waiter **pp = &waiters; *pp; pp = &(*pp)->next)
        if (*pp == w) {
            *pp = w->next;
            return;
        }
}

int64_t futex_wait(uint64_t uaddr, uint32_t val, uint64_t timeout_ms) {
    uint32_t now;
    if (uaddr & 3)
        return -EINVAL;
    if (copy_from_user(&now, uaddr, sizeof now))
        return -EFAULT;
    uint64_t flags = irq_save();
    struct thread *me = thread_current();
    struct waiter w = { me, 0, 0, 0, 0 };
    int r = make_key(uaddr, &w.space, &w.addr);
    if (r) {
        irq_restore(flags);
        return r;
    }
    if (*(volatile uint32_t *)uaddr != val) {
        irq_restore(flags);
        return -EAGAIN;
    }
    if (thread_killed(me)) {
        irq_restore(flags);
        return -EINTR;
    }
    struct waiter **tail = &waiters;
    while (*tail)
        tail = &(*tail)->next;
    *tail = &w;
    if (timeout_ms) {
        me->wake_tick = pit_ticks() + (timeout_ms * PIT_HZ + 999) / 1000;
        me->state = THREAD_SLEEPING;
    } else {
        me->state = THREAD_BLOCKED;
    }
    schedule();
    if (!w.woken)
        unlink_waiter(&w);
    irq_restore(flags);
    if (w.woken)
        return 0;
    if (timeout_ms && !thread_killed(me))
        return -ETIMEDOUT;
    return -EINTR;
}

int64_t futex_wake(uint64_t uaddr, uint64_t count) {
    if (uaddr & 3)
        return -EINVAL;
    if (!user_check(uaddr, 4, 0))
        return -EFAULT;
    uint64_t flags = irq_save();
    uint64_t space, addr;
    int64_t n = make_key(uaddr, &space, &addr);
    if (n) {
        irq_restore(flags);
        return n;
    }
    struct waiter **pp = &waiters;
    while (*pp && (uint64_t)n < count) {
        struct waiter *w = *pp;
        if (w->space == space && w->addr == addr) {
            *pp = w->next;
            w->woken = 1;
            thread_wake(w->thread);
            n++;
        } else {
            pp = &w->next;
        }
    }
    irq_restore(flags);
    return n;
}
