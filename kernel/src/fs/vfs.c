#include <fs/vfs.h>
#include <fs/tarfs.h>
#include <drivers/tty.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <lib/kprintf.h>

static int64_t mem_read(struct file *f, void *buf, uint64_t n) {
    if (f->pos >= f->size)
        return 0;
    if (n > f->size - f->pos)
        n = f->size - f->pos;
    memcpy(buf, f->data + f->pos, n);
    f->pos += n;
    return n;
}

static const struct file_ops mem_ops = { .read = mem_read };

static int64_t console_read(struct file *f, void *buf, uint64_t n) {
    (void)f;
    return tty_read(buf, n);
}

static int64_t console_write(struct file *f, const void *buf, uint64_t n) {
    (void)f;
    return tty_write(buf, n);
}

static const struct file_ops console_ops = { .read = console_read, .write = console_write };

void vfs_init(const void *initrd, uint64_t size) {
    int n = initrd ? tarfs_load(initrd, size) : 0;
    kprintf("vfs: initrd with %d entries\n", n);
}

static struct file *new_file(const struct file_ops *ops) {
    struct file *f = kzalloc(sizeof *f);
    if (f) {
        f->ops = ops;
        f->refs = 1;
    }
    return f;
}

struct file *vfs_open(const char *path) {
    if (strcmp(path, "/dev/console") == 0)
        return new_file(&console_ops);
    const struct tar_entry *e = tarfs_find(path);
    if (!e || e->type != DT_FILE)
        return 0;
    struct file *f = new_file(&mem_ops);
    if (f) {
        f->data = e->data;
        f->size = e->size;
    }
    return f;
}

struct file *vfs_dup(struct file *f) {
    if (f)
        f->refs++;
    return f;
}

void vfs_close(struct file *f) {
    if (f && --f->refs == 0)
        kfree(f);
}

int vfs_readdir(const char *path, uint64_t index, struct dirent *out) {
    while (path[0] == '/' && path[1] == '/')
        path++;
    if (strcmp(path, "/dev") == 0 || strcmp(path, "/dev/") == 0) {
        if (index > 0)
            return 0;
        strcpy(out->name, "console");
        out->size = 0;
        out->type = DT_FILE;
        return 1;
    }
    int r = tarfs_list(path, index, out);
    if (r != 0)
        return r;
    const char *p = path;
    while (*p == '/')
        p++;
    if (*p)
        return 0;
    uint64_t n = 0;
    struct dirent probe;
    while (tarfs_list(path, n, &probe) == 1)
        n++;
    if (index != n)
        return 0;
    strcpy(out->name, "dev");
    out->size = 0;
    out->type = DT_DIR;
    return 1;
}

int64_t vfs_read(struct file *f, void *buf, uint64_t n) {
    return f->ops->read ? f->ops->read(f, buf, n) : -1;
}

int64_t vfs_write(struct file *f, const void *buf, uint64_t n) {
    return f->ops->write ? f->ops->write(f, buf, n) : -1;
}
