#include <fs/vfs.h>
#include <fs/ramfs.h>
#include <drivers/tty.h>
#include <drivers/virtio_blk.h>
#include <mm/heap.h>
#include <lib/string.h>

struct file *file_alloc(void) {
    struct file *f = kzalloc(sizeof *f);
    if (f)
        f->refs = 1;
    return f;
}

void file_free(struct file *f) {
    kfree(f);
}

struct file *vfs_dup(struct file *f) {
    if (f)
        __atomic_add_fetch(&f->refs, 1, __ATOMIC_SEQ_CST);
    return f;
}

void vfs_close(struct file *f) {
    if (!f || __atomic_sub_fetch(&f->refs, 1, __ATOMIC_SEQ_CST) != 0)
        return;
    if (f->ops && f->ops->close)
        f->ops->close(f);
    if (f->mnt)
        __atomic_sub_fetch(&f->mnt->open_files, 1, __ATOMIC_SEQ_CST);
    file_free(f);
}

int64_t vfs_read(struct file *f, void *buf, uint64_t n) {
    if (!f->readable || !f->ops->read)
        return -EBADF;
    return f->ops->read(f, buf, n);
}

int64_t vfs_write(struct file *f, const void *buf, uint64_t n) {
    if (!f->writable || !f->ops->write)
        return -EBADF;
    return f->ops->write(f, buf, n);
}

int64_t vfs_seek(struct file *f, int64_t offset, int whence) {
    if (!f->ops->size)
        return -ESPIPE;
    int64_t base;
    if (whence == SEEK_SET)
        base = 0;
    else if (whence == SEEK_CUR)
        base = f->pos;
    else if (whence == SEEK_END)
        base = f->ops->size(f);
    else
        return -EINVAL;
    if (base + offset < 0)
        return -EINVAL;
    f->pos = base + offset;
    return f->pos;
}

int vfs_poll(struct file *f) {
    if (f->ops->poll)
        return f->ops->poll(f);
    return (f->readable ? POLLIN : 0) | (f->writable ? POLLOUT : 0);
}

static int64_t console_read(struct file *f, void *buf, uint64_t n) {
    (void)f;
    return tty_read(buf, n);
}

static int console_poll(struct file *f) {
    (void)f;
    return POLLOUT | (tty_readable() ? POLLIN : 0);
}

static int64_t console_write(struct file *f, const void *buf, uint64_t n) {
    (void)f;
    return tty_write(buf, n);
}

static int64_t null_read(struct file *f, void *buf, uint64_t n) {
    (void)f;
    (void)buf;
    (void)n;
    return 0;
}

static int64_t null_write(struct file *f, const void *buf, uint64_t n) {
    (void)f;
    (void)buf;
    return n;
}

static int64_t zero_read(struct file *f, void *buf, uint64_t n) {
    (void)f;
    memset(buf, 0, n);
    return n;
}

static uint64_t seed;

static int64_t random_read(struct file *f, void *buf, uint64_t n) {
    (void)f;
    uint32_t lo, hi;
    asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    uint64_t x = __atomic_load_n(&seed, __ATOMIC_RELAXED) ^ ((uint64_t)hi << 32 | lo);
    for (uint64_t i = 0; i < n; i++) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        ((uint8_t *)buf)[i] = (uint8_t)(x >> 24);
    }
    __atomic_store_n(&seed, x, __ATOMIC_RELAXED);
    return n;
}

static int64_t disk_size(struct file *f) {
    (void)f;
    return blk_sectors() * SECTOR_SIZE;
}

static int64_t disk_read(struct file *f, void *buf, uint64_t n) {
    uint64_t total = blk_sectors() * SECTOR_SIZE;
    if (f->pos >= total)
        return 0;
    if (n > total - f->pos)
        n = total - f->pos;
    uint8_t sector[SECTOR_SIZE];
    uint64_t done = 0;
    while (done < n) {
        uint64_t lba = (f->pos + done) / SECTOR_SIZE, off = (f->pos + done) % SECTOR_SIZE;
        if (blk_read(lba, 1, sector))
            return done ? (int64_t)done : -EIO;
        uint64_t chunk = SECTOR_SIZE - off < n - done ? SECTOR_SIZE - off : n - done;
        memcpy((uint8_t *)buf + done, sector + off, chunk);
        done += chunk;
    }
    f->pos += done;
    return done;
}

static const struct file_ops console_ops = { console_read, console_write, 0, 0, console_poll };
static const struct file_ops null_ops = { null_read, null_write, 0, 0, 0 };
static const struct file_ops zero_ops = { zero_read, null_write, 0, 0, 0 };
static const struct file_ops random_ops = { random_read, null_write, 0, 0, 0 };
static const struct file_ops disk_ops = { disk_read, 0, 0, disk_size, 0 };

const struct file_ops *dev_console_ops(void) { return &console_ops; }
const struct file_ops *dev_null_ops(void) { return &null_ops; }
const struct file_ops *dev_zero_ops(void) { return &zero_ops; }
const struct file_ops *dev_disk_ops(void) { return &disk_ops; }
const struct file_ops *dev_random_ops(void) { return &random_ops; }
