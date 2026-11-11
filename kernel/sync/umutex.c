#include <sync/umutex.h>
#include <sync/sync.h>
#include <arch/io.h>
#include <uapi/minios.h>

#define USER_MUTEXES 32

static struct {
    int used;
    mutex_t m;
} table[USER_MUTEXES];

int umutex_create(void) {
    uint64_t flags = irq_save();
    int id = -ENOMEM;
    for (int i = 0; i < USER_MUTEXES; i++) {
        if (!table[i].used) {
            table[i].used = 1;
            table[i].m = (mutex_t){ 0, 0, 0 };
            id = i;
            break;
        }
    }
    irq_restore(flags);
    return id;
}

static mutex_t *get(int id) {
    return id >= 0 && id < USER_MUTEXES && table[id].used ? &table[id].m : 0;
}

int umutex_lock(int id) {
    mutex_t *m = get(id);
    if (!m)
        return -EINVAL;
    if (m->owner == thread_current())
        return -EDEADLK;
    return mutex_lock_checked(m);
}

int umutex_unlock(int id) {
    mutex_t *m = get(id);
    if (!m)
        return -EINVAL;
    if (m->owner != thread_current())
        return -EPERM;
    mutex_unlock(m);
    return 0;
}

int umutex_destroy(int id) {
    mutex_t *m = get(id);
    if (!m)
        return -EINVAL;
    if (m->locked || m->waiters)
        return -EBUSY;
    table[id].used = 0;
    return 0;
}

void umutex_release_thread(struct thread *t) {
    for (int i = 0; i < USER_MUTEXES; i++)
        if (table[i].used)
            mutex_release_owner(&table[i].m, t);
}
