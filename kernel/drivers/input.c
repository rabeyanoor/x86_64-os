#include <drivers/input.h>
#include <sync/spinlock.h>
#include <process/scheduler.h>
#include <arch/io.h>

#define QUEUE_SIZE 256

static struct input_event queue[QUEUE_SIZE];
static unsigned head, tail;
static spinlock_t lock;
static struct thread *waiter;

void input_push(const struct input_event *ev) {
    uint64_t flags = spin_lock_irqsave(&lock);
    unsigned next = (head + 1) % QUEUE_SIZE;
    if (next != tail) {
        queue[head] = *ev;
        head = next;
    }
    if (waiter)
        thread_unblock(waiter);
    spin_unlock_irqrestore(&lock, flags);
}

void input_wait(void) {
    uint64_t flags = irq_save();
    while (head == tail) {
        waiter = thread_current();
        thread_block();
    }
    waiter = 0;
    irq_restore(flags);
}

bool input_pop(struct input_event *ev) {
    uint64_t flags = spin_lock_irqsave(&lock);
    bool ok = head != tail;
    if (ok) {
        *ev = queue[tail];
        tail = (tail + 1) % QUEUE_SIZE;
    }
    spin_unlock_irqrestore(&lock, flags);
    return ok;
}
