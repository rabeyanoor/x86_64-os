#include <sync/sync.h>
#include <sync/waitqueue.h>
#include <arch/io.h>
#include <kernel/printk.h>
#include <uapi/minios.h>

static int deadlocks;

static int would_deadlock(mutex_t *m, struct thread *me) {
    struct thread *owner = m->owner;
    for (int depth = 0; owner && depth < 64; depth++) {
        if (owner == me)
            return 1;
        if (!owner->waiting_on)
            return 0;
        owner = owner->waiting_on->owner;
    }
    return 0;
}

static int lock(mutex_t *m, int check) {
    uint64_t flags = irq_save();
    struct thread *me = thread_current();
    while (m->locked) {
        if (would_deadlock(m, me)) {
            deadlocks++;
            irq_restore(flags);
            if (!check)
                panic("deadlock: %s waits for a mutex it already holds in a cycle", me->name);
            return -EDEADLK;
        }
        me->waiting_on = m;
        waitqueue_push(&m->waiters, me);
        thread_block();
        me->waiting_on = 0;
    }
    m->locked = 1;
    m->owner = me;
    irq_restore(flags);
    return 0;
}

void mutex_lock(mutex_t *m) {
    lock(m, 0);
}

int mutex_lock_checked(mutex_t *m) {
    return lock(m, 1);
}

int mutex_lock_interruptible(mutex_t *m) {
    uint64_t flags = irq_save();
    struct thread *me = thread_current();
    while (m->locked) {
        if (thread_killed(me)) {
            irq_restore(flags);
            return -EINTR;
        }
        me->waiting_on = m;
        waitqueue_push(&m->waiters, me);
        thread_block();
        me->waiting_on = 0;
        waitqueue_remove(&m->waiters, me);
    }
    m->locked = 1;
    m->owner = me;
    irq_restore(flags);
    return 0;
}

int deadlocks_detected(void) {
    return deadlocks;
}

int mutex_trylock(mutex_t *m) {
    uint64_t flags = irq_save();
    int ok = !m->locked;
    if (ok) {
        m->locked = 1;
        m->owner = thread_current();
    }
    irq_restore(flags);
    return ok;
}

static void release(mutex_t *m) {
    m->locked = 0;
    m->owner = 0;
    struct thread *t = waitqueue_pop(&m->waiters);
    if (t)
        thread_unblock(t);
}

void mutex_unlock(mutex_t *m) {
    uint64_t flags = irq_save();
    if (m->owner != thread_current())
        panic("mutex_unlock: not the owner");
    release(m);
    irq_restore(flags);
}

void mutex_release_owner(mutex_t *m, struct thread *t) {
    uint64_t flags = irq_save();
    if (m->locked && m->owner == t)
        release(m);
    irq_restore(flags);
}
