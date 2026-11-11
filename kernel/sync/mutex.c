#include <sync/sync.h>
#include <sync/waitqueue.h>
#include <arch/io.h>
#include <kernel/printk.h>

void mutex_lock(mutex_t *m) {
    uint64_t flags = irq_save();
    while (m->locked) {
        waitqueue_push(&m->waiters, thread_current());
        thread_block();
    }
    m->locked = 1;
    m->owner = thread_current();
    irq_restore(flags);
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

void mutex_unlock(mutex_t *m) {
    uint64_t flags = irq_save();
    if (m->owner != thread_current())
        panic("mutex_unlock: not the owner");
    m->locked = 0;
    m->owner = 0;
    struct thread *t = waitqueue_pop(&m->waiters);
    if (t)
        thread_unblock(t);
    irq_restore(flags);
}
