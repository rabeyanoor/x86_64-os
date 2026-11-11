#include <fs/vfs.h>
#include <fs/initramfs.h>
#include <fs/fat32.h>
#include <drivers/tty.h>
#include <mm/heap.h>
#include <sync/sync.h>
#include <lib/string.h>
#include <kernel/printk.h>

static struct node *root;
static mutex_t lock;
static uint64_t used_bytes;
static struct node *disk_root;

static struct node *new_node(struct node *parent, const char *name, int type) {
    struct node *n = kzalloc(sizeof *n);
    if (!n)
        return 0;
    strncpy(n->name, name, sizeof n->name - 1);
    n->type = type;
    n->parent = parent ? parent : n;
    if (parent) {
        n->sibling = parent->children;
        parent->children = n;
    }
    return n;
}

static struct node *child(struct node *dir, const char *name) {
    for (struct node *c = dir->children; c; c = c->sibling)
        if (strcmp(c->name, name) == 0)
            return c;
    return 0;
}

int vfs_resolve(const char *cwd, const char *path, char *out) {
    char tmp[PATH_MAX * 2];
    if (path[0] == '/') {
        strncpy(tmp, path, sizeof tmp - 1);
    } else {
        strncpy(tmp, cwd && cwd[0] ? cwd : "/", sizeof tmp - 1);
        uint64_t n = strlen(tmp);
        if (n + 1 + strlen(path) >= sizeof tmp)
            return -1;
        tmp[n] = '/';
        strcpy(tmp + n + 1, path);
    }
    tmp[sizeof tmp - 1] = 0;

    uint64_t len = 0;
    out[0] = 0;
    char *p = tmp;
    while (*p) {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        char *start = p;
        while (*p && *p != '/')
            p++;
        uint64_t seg = p - start;
        if (seg == 1 && start[0] == '.')
            continue;
        if (seg == 2 && start[0] == '.' && start[1] == '.') {
            while (len > 0 && out[len - 1] != '/')
                len--;
            if (len > 0)
                len--;
            out[len] = 0;
            continue;
        }
        if (seg >= 64 || len + 1 + seg >= PATH_MAX)
            return -1;
        out[len++] = '/';
        memcpy(out + len, start, seg);
        len += seg;
        out[len] = 0;
    }
    if (len == 0)
        strcpy(out, "/");
    return 0;
}

static struct node *lookup(const char *path, struct node **parent_out, char *last) {
    char norm[PATH_MAX];
    if (vfs_resolve("/", path, norm))
        return 0;
    struct node *cur = root, *parent = root;
    if (last)
        last[0] = 0;
    char *p = norm;
    while (*p) {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        char name[64];
        int i = 0;
        while (*p && *p != '/' && i < 63)
            name[i++] = *p++;
        name[i] = 0;
        int final = *p == 0;
        parent = cur;
        if (final && last)
            strcpy(last, name);
        cur = cur && cur->type == DT_DIR ? child(cur, name) : 0;
        if (!cur && !final)
            parent = 0;
        if (!cur)
            break;
    }
    if (parent_out)
        *parent_out = parent;
    return cur;
}

static struct node *make_path(const char *path, int type) {
    struct node *parent;
    char last[64];
    struct node *n = lookup(path, &parent, last);
    if (n)
        return n->type == type ? n : 0;
    if (!parent || parent->type != DT_DIR || !last[0])
        return 0;
    return new_node(parent, last, type);
}

static int grow(struct node *n, uint64_t need) {
    if (need <= n->cap)
        return 0;
    uint64_t cap = n->cap ? n->cap : 256;
    while (cap < need)
        cap *= 2;
    uint8_t *data = kmalloc(cap);
    if (!data)
        return -1;
    if (n->data) {
        memcpy(data, n->data, n->size);
        kfree(n->data);
    }
    used_bytes += cap - n->cap;
    n->data = data;
    n->cap = cap;
    return 0;
}

static int64_t node_read(struct file *f, void *buf, uint64_t n) {
    mutex_lock(&lock);
    struct node *nd = f->node;
    int64_t r = 0;
    if (f->pos < nd->size) {
        if (n > nd->size - f->pos)
            n = nd->size - f->pos;
        memcpy(buf, nd->data + f->pos, n);
        f->pos += n;
        r = n;
    }
    mutex_unlock(&lock);
    return r;
}

static int64_t node_write(struct file *f, const void *buf, uint64_t n) {
    mutex_lock(&lock);
    struct node *nd = f->node;
    if (f->flags & O_APPEND)
        f->pos = nd->size;
    if (nd->disk)
        nd->dirty = 1;
    int64_t r = -1;
    if (grow(nd, f->pos + n) == 0) {
        if (f->pos > nd->size)
            memset(nd->data + nd->size, 0, f->pos - nd->size);
        memcpy(nd->data + f->pos, buf, n);
        f->pos += n;
        if (f->pos > nd->size)
            nd->size = f->pos;
        r = n;
    }
    mutex_unlock(&lock);
    return r;
}

static const struct file_ops node_ops = { .read = node_read, .write = node_write };

static int64_t console_read(struct file *f, void *buf, uint64_t n) {
    (void)f;
    return tty_read(buf, n);
}

static int64_t console_write(struct file *f, const void *buf, uint64_t n) {
    (void)f;
    return tty_write(buf, n);
}

static const struct file_ops console_ops = { .read = console_read, .write = console_write };

static void disk_path(struct node *n, const char *extra, char *out) {
    const char *parts[32];
    int k = 0;
    if (extra)
        parts[k++] = extra;
    for (; n && n != disk_root && k < 32; n = n->parent)
        parts[k++] = n->name;
    uint64_t len = 0;
    out[0] = 0;
    while (k--) {
        uint64_t l = strlen(parts[k]);
        if (len + l + 2 >= PATH_MAX)
            break;
        out[len++] = '/';
        memcpy(out + len, parts[k], l);
        len += l;
        out[len] = 0;
    }
    if (!len)
        strcpy(out, "/");
}

static void sync_node(struct node *n) {
    if (!n->disk || !n->dirty)
        return;
    char path[PATH_MAX];
    disk_path(n, 0, path);
    if (fat_write(path, n->data, n->size))
        kprintf("disk: could not write %s\n", path);
    n->dirty = 0;
}

static void load_entry(const struct fat_entry *e, void *ctx) {
    struct node *dir = ctx;
    if (child(dir, e->name))
        return;
    struct node *n = new_node(dir, e->name, e->dir ? DT_DIR : DT_FILE);
    if (n) {
        n->disk = 1;
        n->size = e->size;
    }
}

static int load_dir(struct node *dir) {
    char path[PATH_MAX];
    disk_path(dir, 0, path);
    fat_list(path, load_entry, dir);
    int files = 0;
    for (struct node *c = dir->children; c; c = c->sibling) {
        if (c->type == DT_DIR) {
            files += load_dir(c);
            continue;
        }
        uint64_t size = c->size;
        c->size = 0;
        disk_path(c, 0, path);
        if (size && grow(c, size) == 0) {
            int64_t got = fat_read(path, c->data, size);
            c->size = got > 0 ? (uint64_t)got : 0;
        }
        files++;
    }
    return files;
}

void vfs_mount_disk(void) {
    if (fat_mount())
        return;
    mutex_lock(&lock);
    disk_root = make_path("/disk", DT_DIR);
    int files = 0;
    if (disk_root) {
        disk_root->disk = 1;
        files = load_dir(disk_root);
    }
    mutex_unlock(&lock);
    kprintf("[OK] Loaded %d files from /disk\n", files);
}

void vfs_init(const void *initrd, uint64_t size) {
    root = new_node(0, "", DT_DIR);
    const char *dirs[] = { "/bin", "/etc", "/home", "/home/user", "/tmp", "/dev" };
    for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++)
        make_path(dirs[i], DT_DIR);
    make_path("/dev/console", DT_DEV);

    int count = initrd ? tarfs_load(initrd, size) : 0;
    int files = 0;
    for (int i = 0; i < count; i++) {
        const struct tar_entry *e = tarfs_entry(i);
        char path[PATH_MAX];
        ksnprintf(path, sizeof path, "/%s", e->path);
        if (e->type == DT_DIR) {
            make_path(path, DT_DIR);
            continue;
        }
        struct node *n = make_path(path, DT_FILE);
        if (n && grow(n, e->size ? e->size : 1) == 0) {
            memcpy(n->data, e->data, e->size);
            n->size = e->size;
            files++;
        }
    }
    kprintf("[OK] Filesystem: ramfs with %d files\n", files);
}

struct file *vfs_open(const char *path, int flags) {
    mutex_lock(&lock);
    struct node *parent;
    char last[64];
    struct node *n = lookup(path, &parent, last);
    if (!n && (flags & O_CREATE)) {
        int on_disk = parent && parent->disk;
        if (!on_disk || fat_valid_name(last))
            n = make_path(path, DT_FILE);
        if (n && on_disk)
            n->disk = n->dirty = 1;
    }
    struct file *f = 0;
    if (n && n->type != DT_DIR) {
        f = kzalloc(sizeof *f);
        if (f) {
            f->node = n;
            f->flags = flags;
            f->refs = 1;
            f->ops = n->type == DT_DEV ? &console_ops : &node_ops;
            n->opens++;
            if ((flags & O_TRUNC) && n->type == DT_FILE) {
                n->size = 0;
                if (n->disk)
                    n->dirty = 1;
            }
        }
    }
    mutex_unlock(&lock);
    return f;
}

struct file *vfs_dup(struct file *f) {
    if (f)
        __atomic_add_fetch(&f->refs, 1, __ATOMIC_SEQ_CST);
    return f;
}

void vfs_close(struct file *f) {
    if (!f || __atomic_sub_fetch(&f->refs, 1, __ATOMIC_SEQ_CST) != 0)
        return;
    mutex_lock(&lock);
    f->node->opens--;
    sync_node(f->node);
    mutex_unlock(&lock);
    kfree(f);
}

static void fill(struct node *n, struct dirent *out) {
    strncpy(out->name, n->name, sizeof out->name - 1);
    out->name[sizeof out->name - 1] = 0;
    out->size = n->size;
    out->type = n->type == DT_DEV ? DT_FILE : n->type;
}

int vfs_readdir(const char *path, uint64_t index, struct dirent *out) {
    mutex_lock(&lock);
    struct node *d = lookup(path, 0, 0);
    int r = -1;
    if (d && d->type == DT_DIR) {
        uint64_t count = 0;
        for (struct node *c = d->children; c; c = c->sibling)
            count++;
        r = 0;
        if (index < count) {
            struct node *c = d->children;
            for (uint64_t i = 0; i < count - 1 - index; i++)
                c = c->sibling;
            fill(c, out);
            r = 1;
        }
    }
    mutex_unlock(&lock);
    return r;
}

int vfs_stat(const char *path, struct dirent *out) {
    mutex_lock(&lock);
    struct node *n = lookup(path, 0, 0);
    if (n)
        fill(n, out);
    mutex_unlock(&lock);
    return n ? 0 : -1;
}

int vfs_mkdir(const char *path) {
    mutex_lock(&lock);
    int r = -1;
    struct node *parent;
    char last[64];
    if (!lookup(path, &parent, last) && parent) {
        if (parent->disk) {
            char dpath[PATH_MAX];
            disk_path(parent, last, dpath);
            if (fat_valid_name(last) && fat_mkdir(dpath) == 0) {
                struct node *n = make_path(path, DT_DIR);
                if (n)
                    n->disk = 1;
                r = n ? 0 : -1;
            }
        } else {
            r = make_path(path, DT_DIR) ? 0 : -1;
        }
    }
    mutex_unlock(&lock);
    return r;
}

int vfs_unlink(const char *path) {
    mutex_lock(&lock);
    struct node *n = lookup(path, 0, 0);
    int r = -1;
    int ok = n && n != root && n != disk_root && n->type != DT_DEV && !n->children && n->opens == 0;
    if (ok && n->disk) {
        char dpath[PATH_MAX];
        disk_path(n, 0, dpath);
        ok = fat_remove(dpath) == 0;
    }
    if (ok) {
        struct node **pp = &n->parent->children;
        while (*pp != n)
            pp = &(*pp)->sibling;
        *pp = n->sibling;
        used_bytes -= n->cap;
        kfree(n->data);
        kfree(n);
        r = 0;
    }
    mutex_unlock(&lock);
    return r;
}

int64_t vfs_read(struct file *f, void *buf, uint64_t n) {
    return f->ops->read ? f->ops->read(f, buf, n) : -1;
}

int64_t vfs_write(struct file *f, const void *buf, uint64_t n) {
    return f->ops->write ? f->ops->write(f, buf, n) : -1;
}

uint64_t vfs_used_bytes(void) {
    return used_bytes;
}
