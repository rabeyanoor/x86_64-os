#include <drivers/input.h>
#include <sync/spinlock.h>

#define QUEUE_SIZE 256

static struct input_event queue[QUEUE_SIZE];
static unsigned head, tail;
static spinlock_t lock;

void input_push(const struct input_event *ev) {
    uint64_t flags = spin_lock_irqsave(&lock);
    unsigned next = (head + 1) % QUEUE_SIZE;
    if (next != tail) {
        queue[head] = *ev;
        head = next;
    }
    spin_unlock_irqrestore(&lock, flags);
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
