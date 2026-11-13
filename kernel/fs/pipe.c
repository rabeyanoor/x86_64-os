#include <fs/vfs.h>
#include <sync/sync.h>
#include <mm/heap.h>
#include <lib/string.h>

#define PIPE_SIZE 4096

struct pipe {
    uint8_t buf[PIPE_SIZE];
    uint64_t head, tail;
    int readers, writers;
    mutex_t lock;
    semaphore_t readable, writable;
};

static int64_t pipe_read(struct file *f, void *buf, uint64_t n) {
    struct pipe *p = f->priv;
    if (n == 0)
        return 0;
    if (mutex_lock_interruptible(&p->lock))
        return -EINTR;
    while (p->head == p->tail && p->writers > 0) {
        mutex_unlock(&p->lock);
        if (sem_wait_interruptible(&p->readable))
            return -EINTR;
        if (mutex_lock_interruptible(&p->lock))
            return -EINTR;
    }
    uint64_t got = 0;
    while (got < n && p->tail < p->head)
        ((uint8_t *)buf)[got++] = p->buf[p->tail++ % PIPE_SIZE];
    mutex_unlock(&p->lock);
    if (got)
        sem_post(&p->writable);
    return got;
}

static int64_t pipe_write(struct file *f, const void *buf, uint64_t n) {
    struct pipe *p = f->priv;
    uint64_t done = 0;
    if (mutex_lock_interruptible(&p->lock))
        return -EINTR;
    while (done < n) {
        if (p->readers == 0) {
            mutex_unlock(&p->lock);
            return done ? (int64_t)done : -EPIPE;
        }
        if (p->head - p->tail == PIPE_SIZE) {
            mutex_unlock(&p->lock);
            if (sem_wait_interruptible(&p->writable))
                return done ? (int64_t)done : -EINTR;
            if (mutex_lock_interruptible(&p->lock))
                return done ? (int64_t)done : -EINTR;
            continue;
        }
        while (done < n && p->head - p->tail < PIPE_SIZE)
            p->buf[p->head++ % PIPE_SIZE] = ((const uint8_t *)buf)[done++];
        sem_post(&p->readable);
    }
    mutex_unlock(&p->lock);
    return done;
}

static void pipe_release(struct pipe *p, int *count) {
    mutex_lock(&p->lock);
    (*count)--;
    int gone = p->readers == 0 && p->writers == 0;
    sem_post(&p->readable);
    sem_post(&p->writable);
    mutex_unlock(&p->lock);
    if (gone)
        kfree(p);
}

static void read_close(struct file *f) {
    struct pipe *p = f->priv;
    pipe_release(p, &p->readers);
}

static void write_close(struct file *f) {
    struct pipe *p = f->priv;
    pipe_release(p, &p->writers);
}

static int read_poll(struct file *f) {
    struct pipe *p = f->priv;
    int r = 0;
    if (p->head != p->tail)
        r |= POLLIN;
    if (p->writers == 0)
        r |= POLLIN | POLLHUP;
    return r;
}

static int write_poll(struct file *f) {
    struct pipe *p = f->priv;
    if (p->readers == 0)
        return POLLERR;
    return p->head - p->tail < PIPE_SIZE ? POLLOUT : 0;
}

static const struct file_ops read_ops = { pipe_read, 0, read_close, 0, read_poll };
static const struct file_ops write_ops = { 0, pipe_write, write_close, 0, write_poll };

int pipe_create(struct file **read_end, struct file **write_end) {
    struct pipe *p = kzalloc(sizeof *p);
    struct file *r = file_alloc(), *w = file_alloc();
    if (!p || !r || !w) {
        kfree(p);
        file_free(r);
        file_free(w);
        return -ENOMEM;
    }
    sem_init(&p->readable, 0);
    sem_init(&p->writable, 0);
    p->readers = p->writers = 1;
    r->ops = &read_ops;
    r->priv = p;
    r->readable = 1;
    w->ops = &write_ops;
    w->priv = p;
    w->writable = 1;
    *read_end = r;
    *write_end = w;
    return 0;
}
