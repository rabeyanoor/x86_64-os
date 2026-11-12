#include <sync/sync.h>
#include <sync/waitqueue.h>
#include <arch/io.h>
#include <uapi/minios.h>

void sem_init(semaphore_t *s, int64_t count) {
    s->count = count;
    s->waiters = 0;
}

void sem_wait(semaphore_t *s) {
    uint64_t flags = irq_save();
    while (s->count <= 0) {
        waitqueue_push(&s->waiters, thread_current());
        thread_block();
    }
    s->count--;
    irq_restore(flags);
}

int sem_wait_interruptible(semaphore_t *s) {
    uint64_t flags = irq_save();
    struct thread *me = thread_current();
    while (s->count <= 0) {
        if (thread_killed(me)) {
            irq_restore(flags);
            return -EINTR;
        }
        waitqueue_push(&s->waiters, me);
        thread_block();
        waitqueue_remove(&s->waiters, me);
    }
    s->count--;
    irq_restore(flags);
    return 0;
}

int sem_trywait(semaphore_t *s) {
    uint64_t flags = irq_save();
    int ok = s->count > 0;
    if (ok)
        s->count--;
    irq_restore(flags);
    return ok;
}

void sem_post(semaphore_t *s) {
    uint64_t flags = irq_save();
    s->count++;
    struct thread *t = waitqueue_pop(&s->waiters);
    if (t)
        thread_unblock(t);
    irq_restore(flags);
}
