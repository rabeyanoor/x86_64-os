#include <proc/sync.h>
#include <arch/x86_64/io.h>
#include <lib/kprintf.h>

static void enqueue(struct thread **list, struct thread *t) {
    t->wait_next = 0;
    while (*list)
        list = &(*list)->wait_next;
    *list = t;
}

static struct thread *dequeue(struct thread **list) {
    struct thread *t = *list;
    if (t)
        *list = t->wait_next;
    return t;
}

void mutex_lock(mutex_t *m) {
    uint64_t flags = irq_save();
    while (m->locked) {
        enqueue(&m->waiters, thread_current());
        thread_block();
    }
    m->locked = 1;
    m->owner = thread_current();
    irq_restore(flags);
}

void mutex_unlock(mutex_t *m) {
    uint64_t flags = irq_save();
    if (m->owner != thread_current())
        panic("mutex_unlock: not the owner");
    m->locked = 0;
    m->owner = 0;
    struct thread *t = dequeue(&m->waiters);
    if (t)
        thread_unblock(t);
    irq_restore(flags);
}

void sem_init(semaphore_t *s, int64_t count) {
    s->count = count;
    s->waiters = 0;
}

void sem_wait(semaphore_t *s) {
    uint64_t flags = irq_save();
    while (s->count <= 0) {
        enqueue(&s->waiters, thread_current());
        thread_block();
    }
    s->count--;
    irq_restore(flags);
}

void sem_post(semaphore_t *s) {
    uint64_t flags = irq_save();
    s->count++;
    struct thread *t = dequeue(&s->waiters);
    if (t)
        thread_unblock(t);
    irq_restore(flags);
}
