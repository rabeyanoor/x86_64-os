#include <fs/ramfs.h>
#include <drivers/rtc.h>
#include <mm/heap.h>
#include <sync/sync.h>
#include <lib/string.h>

struct rnode {
    char name[64];
    int type;
    uint32_t mode, uid, mtime;
    struct rnode *parent, *children, *sibling;
    uint8_t *data;
    uint64_t size, cap;
    int opens;
    const struct file_ops *dev;
    void *dev_priv;
};

struct ramfs {
    struct rnode *root;
    mutex_t lock;
    uint64_t used;
};

static struct rnode *new_node(struct rnode *parent, const char *name, int type, uint32_t mode, uint32_t uid) {
    struct rnode *n = kzalloc(sizeof *n);
    if (!n)
        return 0;
    strncpy(n->name, name, sizeof n->name - 1);
    n->type = type;
    n->mode = mode;
    n->uid = uid;
    n->mtime = time_now();
    n->parent = parent ? parent : n;
    if (parent) {
        struct rnode **pp = &parent->children;
        while (*pp)
            pp = &(*pp)->sibling;
        *pp = n;
        parent->mtime = n->mtime;
    }
    return n;
}

static struct rnode *child(struct rnode *dir, const char *name) {
    for (struct rnode *c = dir->children; c; c = c->sibling)
        if (strcmp(c->name, name) == 0)
            return c;
    return 0;
}

static struct rnode *walk(struct ramfs *fs, const char *path, struct rnode **parent, char *last) {
    struct rnode *cur = fs->root, *par = 0;
    if (last)
        last[0] = 0;
    const char *p = path;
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
        while (*p == '/')
            p++;
        par = cur;
        if (last)
            strcpy(last, name);
        if (!cur || cur->type != DT_DIR) {
            par = 0;
            cur = 0;
            break;
        }
        cur = child(cur, name);
        if (!cur && *p)
            par = 0;
        if (!cur)
            break;
    }
    if (parent)
        *parent = par;
    return cur;
}

static int grow(struct ramfs *fs, struct rnode *n, uint64_t need) {
    if (need <= n->cap)
        return 0;
    uint64_t cap = n->cap ? n->cap : 256;
    while (cap < need)
        cap *= 2;
    uint8_t *data = kmalloc(cap);
    if (!data)
        return -ENOSPC;
    if (n->data) {
        memcpy(data, n->data, n->size);
        kfree(n->data);
    }
    fs->used += cap - n->cap;
    n->data = data;
    n->cap = cap;
    return 0;
}

void *ramfs_create(void) {
    struct ramfs *fs = kzalloc(sizeof *fs);
    if (!fs)
        return 0;
    fs->root = new_node(0, "", DT_DIR, 0755, UID_ROOT);
    return fs;
}

int ramfs_mknod(void *v, const char *path, int type, uint32_t mode, uint32_t uid,
                const struct file_ops *dev, void *dev_priv) {
    struct ramfs *fs = v;
    mutex_lock(&fs->lock);
    struct rnode *parent;
    char last[64];
    struct rnode *n = walk(fs, path, &parent, last);
    int r = 0;
    if (n) {
        r = n->type == type ? 0 : -EEXIST;
    } else if (!parent || !last[0]) {
        r = -ENOENT;
    } else {
        n = new_node(parent, last, type, mode, uid);
        if (!n)
            r = -ENOMEM;
        else {
            n->dev = dev;
            n->dev_priv = dev_priv;
        }
    }
    mutex_unlock(&fs->lock);
    return r;
}

int ramfs_put(void *v, const char *path, const void *data, uint64_t size, uint32_t mode, uint32_t uid) {
    struct ramfs *fs = v;
    int r = ramfs_mknod(fs, path, DT_FILE, mode, uid, 0, 0);
    if (r)
        return r;
    mutex_lock(&fs->lock);
    struct rnode *n = walk(fs, path, 0, 0);
    r = grow(fs, n, size ? size : 1);
    if (r == 0) {
        memcpy(n->data, data, size);
        n->size = size;
    }
    mutex_unlock(&fs->lock);
    return r;
}

struct ramfile {
    struct ramfs *fs;
    struct rnode *node;
};

static int64_t node_read(struct file *f, void *buf, uint64_t n) {
    struct ramfile *rf = f->priv;
    mutex_lock(&rf->fs->lock);
    struct rnode *nd = rf->node;
    int64_t r = 0;
    if (f->pos < nd->size) {
        if (n > nd->size - f->pos)
            n = nd->size - f->pos;
        memcpy(buf, nd->data + f->pos, n);
        f->pos += n;
        r = n;
    }
    mutex_unlock(&rf->fs->lock);
    return r;
}

static int64_t node_write(struct file *f, const void *buf, uint64_t n) {
    struct ramfile *rf = f->priv;
    mutex_lock(&rf->fs->lock);
    struct rnode *nd = rf->node;
    if (f->flags & O_APPEND)
        f->pos = nd->size;
    int64_t r = grow(rf->fs, nd, f->pos + n);
    if (r == 0) {
        if (f->pos > nd->size)
            memset(nd->data + nd->size, 0, f->pos - nd->size);
        memcpy(nd->data + f->pos, buf, n);
        f->pos += n;
        if (f->pos > nd->size)
            nd->size = f->pos;
        nd->mtime = time_now();
        r = n;
    }
    mutex_unlock(&rf->fs->lock);
    return r;
}

static void node_close(struct file *f) {
    struct ramfile *rf = f->priv;
    mutex_lock(&rf->fs->lock);
    rf->node->opens--;
    mutex_unlock(&rf->fs->lock);
    kfree(rf);
}

static int64_t node_size(struct file *f) {
    struct ramfile *rf = f->priv;
    return rf->node->size;
}

static const struct file_ops node_ops = { node_read, node_write, node_close, node_size, 0 };

static int r_open(struct vfs_mount *m, const char *path, int flags, uint32_t uid, struct file *f) {
    struct ramfs *fs = m->fs;
    mutex_lock(&fs->lock);
    struct rnode *parent;
    char last[64];
    struct rnode *n = walk(fs, path, &parent, last);
    int r = 0;
    if (!n && (flags & O_CREATE)) {
        if (!parent || !last[0])
            r = -ENOENT;
        else if (!(n = new_node(parent, last, DT_FILE, 0644, uid)))
            r = -ENOMEM;
    } else if (!n) {
        r = -ENOENT;
    }
    if (r == 0 && n->type == DT_DIR)
        r = -EISDIR;
    if (r == 0 && n->type == DT_DEV) {
        f->ops = n->dev;
        f->priv = n->dev_priv;
    } else if (r == 0) {
        struct ramfile *rf = kmalloc(sizeof *rf);
        if (!rf) {
            r = -ENOMEM;
        } else {
            rf->fs = fs;
            rf->node = n;
            n->opens++;
            f->ops = &node_ops;
            f->priv = rf;
            if (flags & O_TRUNC) {
                n->size = 0;
                n->mtime = time_now();
            }
        }
    }
    mutex_unlock(&fs->lock);
    return r;
}

static void fill(struct rnode *n, struct dirent *out) {
    strncpy(out->name, n->name, sizeof out->name - 1);
    out->name[sizeof out->name - 1] = 0;
    out->size = n->size;
    out->type = n->type;
    out->mode = n->mode;
    out->uid = n->uid;
    out->mtime = n->mtime;
}

static int r_stat(struct vfs_mount *m, const char *path, struct dirent *out) {
    struct ramfs *fs = m->fs;
    mutex_lock(&fs->lock);
    struct rnode *n = walk(fs, path, 0, 0);
    if (n)
        fill(n, out);
    mutex_unlock(&fs->lock);
    return n ? 0 : -ENOENT;
}

static int r_readdir(struct vfs_mount *m, const char *path, uint64_t index, struct dirent *out) {
    struct ramfs *fs = m->fs;
    mutex_lock(&fs->lock);
    struct rnode *d = walk(fs, path, 0, 0);
    int r = -ENOTDIR;
    if (d && d->type == DT_DIR) {
        struct rnode *c = d->children;
        for (uint64_t i = 0; c && i < index; i++)
            c = c->sibling;
        r = 0;
        if (c) {
            fill(c, out);
            r = 1;
        }
    } else if (!d) {
        r = -ENOENT;
    }
    mutex_unlock(&fs->lock);
    return r;
}

static int r_mkdir(struct vfs_mount *m, const char *path, uint32_t uid) {
    struct ramfs *fs = m->fs;
    mutex_lock(&fs->lock);
    struct rnode *parent;
    char last[64];
    int r = 0;
    if (walk(fs, path, &parent, last))
        r = -EEXIST;
    else if (!parent || !last[0])
        r = -ENOENT;
    else if (!new_node(parent, last, DT_DIR, 0755, uid))
        r = -ENOMEM;
    mutex_unlock(&fs->lock);
    return r;
}

static int r_unlink(struct vfs_mount *m, const char *path) {
    struct ramfs *fs = m->fs;
    mutex_lock(&fs->lock);
    struct rnode *n = walk(fs, path, 0, 0);
    int r = 0;
    if (!n)
        r = -ENOENT;
    else if (n == fs->root || n->type == DT_DEV || n->opens)
        r = -EBUSY;
    else if (n->children)
        r = -ENOTEMPTY;
    if (r == 0) {
        struct rnode **pp = &n->parent->children;
        while (*pp != n)
            pp = &(*pp)->sibling;
        *pp = n->sibling;
        n->parent->mtime = time_now();
        fs->used -= n->cap;
        kfree(n->data);
        kfree(n);
    }
    mutex_unlock(&fs->lock);
    return r;
}

static int r_chmod(struct vfs_mount *m, const char *path, uint32_t mode) {
    struct ramfs *fs = m->fs;
    mutex_lock(&fs->lock);
    struct rnode *n = walk(fs, path, 0, 0);
    if (n)
        n->mode = mode & 07777;
    mutex_unlock(&fs->lock);
    return n ? 0 : -ENOENT;
}

static int r_chown(struct vfs_mount *m, const char *path, uint32_t owner) {
    struct ramfs *fs = m->fs;
    mutex_lock(&fs->lock);
    struct rnode *n = walk(fs, path, 0, 0);
    if (n) {
        n->uid = owner;
        n->mode &= 0777;
    }
    mutex_unlock(&fs->lock);
    return n ? 0 : -ENOENT;
}

static void free_tree(struct ramfs *fs, struct rnode *n) {
    while (n->children) {
        struct rnode *c = n->children;
        n->children = c->sibling;
        free_tree(fs, c);
    }
    kfree(n->data);
    kfree(n);
}

static void r_unmount(struct vfs_mount *m) {
    struct ramfs *fs = m->fs;
    free_tree(fs, fs->root);
    kfree(fs);
}

static uint64_t r_used(struct vfs_mount *m) {
    return ((struct ramfs *)m->fs)->used;
}

const struct fs_ops ramfs_ops = {
    .open = r_open, .stat = r_stat, .readdir = r_readdir, .mkdir = r_mkdir,
    .unlink = r_unlink, .chmod = r_chmod, .chown = r_chown, .unmount = r_unmount, .used_bytes = r_used,
};
