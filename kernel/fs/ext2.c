#include <fs/ext2.h>
#include <fs/vfs.h>
#include <fs/gpt.h>
#include <drivers/virtio_blk.h>
#include <drivers/rtc.h>
#include <mm/heap.h>
#include <sync/sync.h>
#include <kernel/printk.h>
#include <lib/string.h>

#define MAGIC        0xEF53
#define ROOT_INO     2
#define NDIR         12
#define S_IFDIR      0x4000
#define S_IFREG      0x8000
#define INDEX_FL     0x1000
#define INCOMPAT_OK  0x0002
#define RO_COMPAT_OK 0x0003
#define MAX_FILE     (32u * 1024 * 1024)

struct inode {
    uint16_t mode, uid;
    uint32_t size, atime, ctime, mtime, dtime;
    uint16_t gid, links;
    uint32_t blocks, flags, osd1;
    uint32_t block[15];
    uint32_t generation, file_acl, size_high, faddr;
    uint8_t osd2[12];
};

struct group {
    uint32_t block_bitmap, inode_bitmap, inode_table;
    uint16_t free_blocks, free_inodes, used_dirs, pad;
    uint8_t reserved[12];
};

struct ext2 {
    uint64_t start;
    uint32_t bsize, inode_size, inodes_per_group, blocks_per_group, groups, first_data, inodes, blocks;
    uint32_t free_blocks, free_inodes;
    int readonly;
    uint8_t super[1024];
    struct group *gd;
    uint32_t gd_blocks;
};

static struct ext2 fs;
static int mounted;
static mutex_t lock;

static int read_block(uint32_t b, void *buf) {
    uint32_t spb = fs.bsize / SECTOR_SIZE;
    return blk_read(fs.start + (uint64_t)b * spb, spb, buf);
}

static int write_block(uint32_t b, const void *buf) {
    uint32_t spb = fs.bsize / SECTOR_SIZE;
    return blk_write(fs.start + (uint64_t)b * spb, spb, buf);
}

static uint32_t get32(const uint8_t *p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static int save_super(void) {
    put32(fs.super + 12, fs.free_blocks);
    put32(fs.super + 16, fs.free_inodes);
    put32(fs.super + 44, time_now());
    if (blk_write(fs.start + 2, 2, fs.super))
        return -1;
    uint8_t *buf = kmalloc(fs.bsize);
    if (!buf)
        return -1;
    int r = 0;
    for (uint32_t i = 0; i < fs.gd_blocks && !r; i++) {
        memset(buf, 0, fs.bsize);
        uint32_t bytes = fs.groups * sizeof(struct group) - i * fs.bsize;
        memcpy(buf, (uint8_t *)fs.gd + i * fs.bsize, bytes > fs.bsize ? fs.bsize : bytes);
        r = write_block(fs.first_data + 1 + i, buf);
    }
    kfree(buf);
    return r;
}

static int inode_io(uint32_t ino, struct inode *in, int write) {
    if (ino == 0 || ino > fs.inodes)
        return -1;
    uint32_t g = (ino - 1) / fs.inodes_per_group, idx = (ino - 1) % fs.inodes_per_group;
    uint64_t off = (uint64_t)idx * fs.inode_size;
    uint32_t block = fs.gd[g].inode_table + (uint32_t)(off / fs.bsize);
    uint8_t *buf = kmalloc(fs.bsize);
    if (!buf || read_block(block, buf)) {
        kfree(buf);
        return -1;
    }
    int r = 0;
    if (write) {
        memcpy(buf + off % fs.bsize, in, sizeof *in);
        r = write_block(block, buf);
    } else {
        memcpy(in, buf + off % fs.bsize, sizeof *in);
    }
    kfree(buf);
    return r;
}

static uint32_t alloc_bit(int inode_map, uint32_t prefer_group) {
    uint8_t *buf = kmalloc(fs.bsize);
    if (!buf)
        return 0;
    for (uint32_t k = 0; k < fs.groups; k++) {
        uint32_t g = (prefer_group + k) % fs.groups;
        struct group *gd = &fs.gd[g];
        if ((inode_map ? gd->free_inodes : gd->free_blocks) == 0)
            continue;
        uint32_t map = inode_map ? gd->inode_bitmap : gd->block_bitmap;
        uint32_t per = inode_map ? fs.inodes_per_group : fs.blocks_per_group;
        if (read_block(map, buf))
            break;
        for (uint32_t i = 0; i < per; i++) {
            if (buf[i / 8] & (1 << (i % 8)))
                continue;
            uint32_t value = inode_map ? g * fs.inodes_per_group + i + 1 : fs.first_data + g * fs.blocks_per_group + i;
            if (!inode_map && value >= fs.blocks)
                break;
            if (inode_map && value < get32(fs.super + 84) && fs.inode_size)
                continue;
            buf[i / 8] |= (uint8_t)(1 << (i % 8));
            if (write_block(map, buf))
                break;
            if (inode_map) {
                gd->free_inodes--;
                fs.free_inodes--;
            } else {
                gd->free_blocks--;
                fs.free_blocks--;
            }
            kfree(buf);
            return value;
        }
    }
    kfree(buf);
    return 0;
}

static void free_bit(int inode_map, uint32_t value) {
    uint32_t g, i;
    if (inode_map) {
        g = (value - 1) / fs.inodes_per_group;
        i = (value - 1) % fs.inodes_per_group;
    } else {
        g = (value - fs.first_data) / fs.blocks_per_group;
        i = (value - fs.first_data) % fs.blocks_per_group;
    }
    if (g >= fs.groups)
        return;
    uint8_t *buf = kmalloc(fs.bsize);
    uint32_t map = inode_map ? fs.gd[g].inode_bitmap : fs.gd[g].block_bitmap;
    if (buf && read_block(map, buf) == 0 && (buf[i / 8] & (1 << (i % 8)))) {
        buf[i / 8] &= (uint8_t)~(1 << (i % 8));
        if (write_block(map, buf) == 0) {
            if (inode_map) {
                fs.gd[g].free_inodes++;
                fs.free_inodes++;
            } else {
                fs.gd[g].free_blocks++;
                fs.free_blocks++;
            }
        }
    }
    kfree(buf);
}

static uint32_t new_block(struct inode *in) {
    uint32_t b = alloc_bit(0, 0);
    if (!b)
        return 0;
    uint8_t *zero = kzalloc(fs.bsize);
    if (!zero || write_block(b, zero)) {
        kfree(zero);
        free_bit(0, b);
        return 0;
    }
    kfree(zero);
    in->blocks += fs.bsize / SECTOR_SIZE;
    return b;
}

static uint32_t indirect(struct inode *in, uint32_t *slot, uint32_t index, int alloc, int *dirty) {
    if (!*slot) {
        if (!alloc)
            return 0;
        *slot = new_block(in);
        if (!*slot)
            return 0;
        *dirty = 1;
    }
    uint32_t *table = kmalloc(fs.bsize);
    if (!table || read_block(*slot, table)) {
        kfree(table);
        return 0;
    }
    uint32_t v = table[index];
    if (!v && alloc) {
        v = new_block(in);
        if (v) {
            table[index] = v;
            write_block(*slot, table);
        }
    }
    kfree(table);
    return v;
}

static uint32_t bmap(struct inode *in, uint32_t n, int alloc, int *dirty) {
    uint32_t per = fs.bsize / 4;
    if (n < NDIR) {
        if (!in->block[n] && alloc) {
            in->block[n] = new_block(in);
            *dirty = 1;
        }
        return in->block[n];
    }
    n -= NDIR;
    if (n < per)
        return indirect(in, &in->block[12], n, alloc, dirty);
    n -= per;
    if (n >= per * per)
        return 0;
    uint32_t mid = indirect(in, &in->block[13], n / per, alloc, dirty);
    if (!mid)
        return 0;
    uint32_t *table = kmalloc(fs.bsize);
    if (!table || read_block(mid, table)) {
        kfree(table);
        return 0;
    }
    uint32_t v = table[n % per];
    if (!v && alloc) {
        v = new_block(in);
        if (v) {
            table[n % per] = v;
            write_block(mid, table);
        }
    }
    kfree(table);
    return v;
}

static void free_table(uint32_t block, int depth) {
    if (!block)
        return;
    if (depth) {
        uint32_t *table = kmalloc(fs.bsize);
        if (table && read_block(block, table) == 0)
            for (uint32_t i = 0; i < fs.bsize / 4; i++)
                free_table(table[i], depth - 1);
        kfree(table);
    }
    free_bit(0, block);
}

static void truncate(struct inode *in) {
    for (int i = 0; i < NDIR; i++)
        free_table(in->block[i], 0);
    free_table(in->block[12], 1);
    free_table(in->block[13], 2);
    free_table(in->block[14], 3);
    memset(in->block, 0, sizeof in->block);
    in->blocks = 0;
    in->size = 0;
    in->size_high = 0;
}

static int read_data(struct inode *in, uint8_t *out, uint32_t size) {
    uint8_t *buf = kmalloc(fs.bsize);
    if (!buf)
        return -1;
    int dirty = 0;
    for (uint32_t done = 0, n = 0; done < size; n++) {
        uint32_t b = bmap(in, n, 0, &dirty), chunk = size - done > fs.bsize ? fs.bsize : size - done;
        if (b) {
            if (read_block(b, buf)) {
                kfree(buf);
                return -1;
            }
            memcpy(out + done, buf, chunk);
        } else {
            memset(out + done, 0, chunk);
        }
        done += chunk;
    }
    kfree(buf);
    return 0;
}

static int write_data(uint32_t ino, struct inode *in, const uint8_t *data, uint32_t size) {
    truncate(in);
    uint8_t *buf = kmalloc(fs.bsize);
    if (!buf)
        return -1;
    int dirty = 0, r = 0;
    for (uint32_t done = 0, n = 0; done < size && !r; n++) {
        uint32_t chunk = size - done > fs.bsize ? fs.bsize : size - done;
        uint32_t b = bmap(in, n, 1, &dirty);
        if (!b) {
            r = -1;
            break;
        }
        memset(buf, 0, fs.bsize);
        memcpy(buf, data + done, chunk);
        r = write_block(b, buf);
        done += chunk;
    }
    kfree(buf);
    in->size = r ? 0 : size;
    in->mtime = in->ctime = time_now();
    inode_io(ino, in, 1);
    save_super();
    return r;
}

struct entry {
    uint32_t inode;
    uint16_t rec_len;
    uint8_t name_len, type;
    char name[];
} __attribute__((packed));

typedef int (*dir_fn)(struct entry *e, uint8_t *block, uint32_t off, void *ctx);

static int each_entry(struct inode *dir, dir_fn fn, void *ctx, uint32_t *found_block) {
    uint8_t *buf = kmalloc(fs.bsize);
    if (!buf)
        return -1;
    int dirty = 0;
    for (uint32_t n = 0; n * fs.bsize < dir->size; n++) {
        uint32_t b = bmap(dir, n, 0, &dirty);
        if (!b || read_block(b, buf))
            continue;
        for (uint32_t off = 0; off + 8 <= fs.bsize;) {
            struct entry *e = (struct entry *)(buf + off);
            if (e->rec_len < 8 || off + e->rec_len > fs.bsize)
                break;
            int r = fn(e, buf, off, ctx);
            if (r > 0) {
                if (found_block)
                    *found_block = b;
                if (r == 2)
                    write_block(b, buf);
                kfree(buf);
                return 1;
            }
            off += e->rec_len;
        }
    }
    kfree(buf);
    return 0;
}

struct find {
    const char *name;
    int len;
    uint32_t ino;
};

static int find_fn(struct entry *e, uint8_t *block, uint32_t off, void *ctx) {
    (void)block;
    (void)off;
    struct find *f = ctx;
    if (e->inode && e->name_len == f->len && memcmp(e->name, f->name, f->len) == 0) {
        f->ino = e->inode;
        return 1;
    }
    return 0;
}

static uint32_t lookup(const char *path, struct inode *out) {
    uint32_t ino = ROOT_INO;
    struct inode in;
    if (inode_io(ino, &in, 0))
        return 0;
    while (*path) {
        while (*path == '/')
            path++;
        if (!*path)
            break;
        const char *end = path;
        while (*end && *end != '/')
            end++;
        if (!(in.mode & S_IFDIR))
            return 0;
        struct find f = { path, (int)(end - path), 0 };
        if (each_entry(&in, find_fn, &f, 0) != 1 || inode_io(f.ino, &in, 0))
            return 0;
        ino = f.ino;
        path = end;
    }
    if (out)
        *out = in;
    return ino;
}

static int split(const char *path, char *parent, const char **name) {
    const char *slash = path;
    for (const char *p = path; *p; p++)
        if (*p == '/')
            slash = p;
    uint64_t n = (uint64_t)(slash - path);
    if (n >= PATH_MAX)
        return -1;
    memcpy(parent, path, n);
    parent[n ? n : 1] = 0;
    if (!n)
        parent[0] = '/';
    *name = slash + 1;
    int len = (int)strlen(*name);
    return len > 0 && len < 256 ? 0 : -1;
}

struct add {
    const char *name;
    int len;
    uint32_t ino;
    uint8_t type;
};

static uint16_t entry_size(int name_len) {
    return (uint16_t)((8 + name_len + 3) & ~3);
}

static int add_fn(struct entry *e, uint8_t *block, uint32_t off, void *ctx) {
    (void)block;
    (void)off;
    struct add *a = ctx;
    uint16_t need = entry_size(a->len);
    uint16_t used = e->inode ? entry_size(e->name_len) : 0;
    if (e->rec_len < used + need)
        return 0;
    struct entry *n = e;
    if (e->inode) {
        n = (struct entry *)((uint8_t *)e + used);
        n->rec_len = (uint16_t)(e->rec_len - used);
        e->rec_len = used;
    }
    n->inode = a->ino;
    n->name_len = (uint8_t)a->len;
    n->type = a->type;
    memcpy(n->name, a->name, a->len);
    return 2;
}

static int add_entry(uint32_t dir_ino, struct inode *dir, const char *name, uint32_t ino, uint8_t type) {
    struct add a = { name, (int)strlen(name), ino, type };
    dir->flags &= ~INDEX_FL;
    if (each_entry(dir, add_fn, &a, 0) == 1) {
        dir->mtime = dir->ctime = time_now();
        return inode_io(dir_ino, dir, 1);
    }
    int dirty = 0;
    uint32_t b = bmap(dir, dir->size / fs.bsize, 1, &dirty);
    if (!b)
        return -1;
    uint8_t *buf = kzalloc(fs.bsize);
    if (!buf)
        return -1;
    struct entry *e = (struct entry *)buf;
    e->inode = ino;
    e->rec_len = (uint16_t)fs.bsize;
    e->name_len = (uint8_t)a.len;
    e->type = type;
    memcpy(e->name, name, a.len);
    int r = write_block(b, buf);
    kfree(buf);
    dir->size += fs.bsize;
    dir->mtime = dir->ctime = time_now();
    return r || inode_io(dir_ino, dir, 1);
}

struct del {
    const char *name;
    int len;
    struct entry *prev;
    uint32_t block_start;
};

static int del_fn(struct entry *e, uint8_t *block, uint32_t off, void *ctx) {
    struct del *d = ctx;
    if (off == 0)
        d->prev = 0;
    if (e->inode && e->name_len == d->len && memcmp(e->name, d->name, d->len) == 0) {
        if (d->prev)
            d->prev->rec_len = (uint16_t)(d->prev->rec_len + e->rec_len);
        else
            e->inode = 0;
        (void)block;
        return 2;
    }
    d->prev = e;
    return 0;
}

struct count {
    int entries;
};

static int count_fn(struct entry *e, uint8_t *block, uint32_t off, void *ctx) {
    (void)block;
    (void)off;
    struct count *c = ctx;
    if (e->inode && !(e->name_len == 1 && e->name[0] == '.') &&
        !(e->name_len == 2 && e->name[0] == '.' && e->name[1] == '.'))
        c->entries++;
    return 0;
}

static uint32_t create(const char *path, uint16_t mode, uint32_t uid, struct inode *out) {
    char parent[PATH_MAX];
    const char *name;
    struct inode dir;
    if (split(path, parent, &name))
        return 0;
    uint32_t dino = lookup(parent, &dir);
    if (!dino || !(dir.mode & S_IFDIR))
        return 0;
    uint32_t ino = alloc_bit(1, (dino - 1) / fs.inodes_per_group);
    if (!ino)
        return 0;
    struct inode in;
    memset(&in, 0, sizeof in);
    in.mode = mode;
    in.uid = (uint16_t)uid;
    in.gid = (uint16_t)uid;
    in.links = 1;
    in.atime = in.ctime = in.mtime = time_now();
    int dirty = 0;
    if (mode & S_IFDIR) {
        in.links = 2;
        uint32_t b = bmap(&in, 0, 1, &dirty);
        uint8_t *buf = b ? kzalloc(fs.bsize) : 0;
        if (!buf) {
            free_bit(1, ino);
            return 0;
        }
        struct entry *dot = (struct entry *)buf;
        dot->inode = ino;
        dot->rec_len = 12;
        dot->name_len = 1;
        dot->type = 2;
        dot->name[0] = '.';
        struct entry *up = (struct entry *)(buf + 12);
        up->inode = dino;
        up->rec_len = (uint16_t)(fs.bsize - 12);
        up->name_len = 2;
        up->type = 2;
        up->name[0] = up->name[1] = '.';
        write_block(b, buf);
        kfree(buf);
        in.size = fs.bsize;
    }
    if (inode_io(ino, &in, 1) || add_entry(dino, &dir, name, ino, (mode & S_IFDIR) ? 2 : 1)) {
        truncate(&in);
        free_bit(1, ino);
        save_super();
        return 0;
    }
    if (mode & S_IFDIR) {
        dir.links++;
        inode_io(dino, &dir, 1);
        fs.gd[(ino - 1) / fs.inodes_per_group].used_dirs++;
    }
    save_super();
    if (out)
        *out = in;
    return ino;
}

struct efile {
    uint32_t ino;
    uint8_t *buf;
    uint64_t size, cap;
    int dirty;
};

static int grow(struct efile *ef, uint64_t need) {
    if (need <= ef->cap)
        return 0;
    if (need > MAX_FILE)
        return -1;
    uint64_t cap = ef->cap ? ef->cap : 512;
    while (cap < need)
        cap *= 2;
    uint8_t *b = kmalloc(cap);
    if (!b)
        return -1;
    if (ef->buf) {
        memcpy(b, ef->buf, ef->size);
        kfree(ef->buf);
    }
    ef->buf = b;
    ef->cap = cap;
    return 0;
}

static int64_t ef_read(struct file *f, void *buf, uint64_t n) {
    struct efile *ef = f->priv;
    if (f->pos >= ef->size)
        return 0;
    if (n > ef->size - f->pos)
        n = ef->size - f->pos;
    memcpy(buf, ef->buf + f->pos, n);
    f->pos += n;
    return n;
}

static int64_t ef_write(struct file *f, const void *buf, uint64_t n) {
    struct efile *ef = f->priv;
    if (f->flags & O_APPEND)
        f->pos = ef->size;
    if (grow(ef, f->pos + n))
        return -ENOSPC;
    if (f->pos > ef->size)
        memset(ef->buf + ef->size, 0, f->pos - ef->size);
    memcpy(ef->buf + f->pos, buf, n);
    f->pos += n;
    if (f->pos > ef->size)
        ef->size = f->pos;
    ef->dirty = 1;
    return n;
}

static void ef_close(struct file *f) {
    struct efile *ef = f->priv;
    if (ef->dirty) {
        mutex_lock(&lock);
        struct inode in;
        if (inode_io(ef->ino, &in, 0) || write_data(ef->ino, &in, ef->buf, (uint32_t)ef->size))
            kprintf("ext2: could not save inode %u\n", ef->ino);
        mutex_unlock(&lock);
    }
    kfree(ef->buf);
    kfree(ef);
}

static int64_t ef_size(struct file *f) {
    return ((struct efile *)f->priv)->size;
}

static const struct file_ops efile_ops = { ef_read, ef_write, ef_close, ef_size, 0 };

static int v_open(struct vfs_mount *m, const char *path, int flags, uint32_t uid, struct file *f) {
    (void)m;
    mutex_lock(&lock);
    struct inode in;
    uint32_t ino = lookup(path, &in);
    int r = 0;
    if (ino && (in.mode & S_IFDIR))
        r = -EISDIR;
    else if (!ino && !(flags & O_CREATE))
        r = -ENOENT;
    else if ((flags & (O_CREATE | O_TRUNC | O_WRITE | O_APPEND)) && fs.readonly)
        r = -EROFS;
    else if (!ino && !(ino = create(path, S_IFREG | 0644, uid, &in)))
        r = -EIO;
    struct efile *ef = r ? 0 : kzalloc(sizeof *ef);
    if (!r && !ef)
        r = -ENOMEM;
    if (!r) {
        ef->ino = ino;
        if (!(flags & O_TRUNC) && in.size) {
            if (in.size > MAX_FILE || grow(ef, in.size) || read_data(&in, ef->buf, in.size))
                r = -EIO;
            else
                ef->size = in.size;
        }
        ef->dirty = (flags & O_TRUNC) != 0 && in.size;
    }
    if (r && ef) {
        kfree(ef->buf);
        kfree(ef);
    }
    mutex_unlock(&lock);
    if (!r) {
        f->ops = &efile_ops;
        f->priv = ef;
    }
    return r;
}

static void to_dirent(const char *name, int len, const struct inode *in, struct dirent *out) {
    memset(out, 0, sizeof *out);
    if (len > (int)sizeof out->name - 1)
        len = sizeof out->name - 1;
    memcpy(out->name, name, len);
    out->type = (in->mode & S_IFDIR) ? DT_DIR : DT_FILE;
    out->size = (in->mode & S_IFDIR) ? 0 : in->size;
    out->mode = in->mode & 0777;
    out->uid = in->uid;
    out->mtime = in->mtime;
}

static int v_stat(struct vfs_mount *m, const char *path, struct dirent *out) {
    (void)m;
    mutex_lock(&lock);
    struct inode in;
    uint32_t ino = lookup(path, &in);
    if (ino) {
        const char *base = path;
        for (const char *p = path; *p; p++)
            if (*p == '/' && p[1])
                base = p + 1;
        to_dirent(*base == '/' || !*base ? "/" : base, (int)strlen(*base == '/' || !*base ? "/" : base), &in, out);
    }
    mutex_unlock(&lock);
    return ino ? 0 : -ENOENT;
}

struct pick {
    uint64_t want, seen;
    struct dirent *out;
    int found;
};

static int pick_fn(struct entry *e, uint8_t *block, uint32_t off, void *ctx) {
    (void)block;
    (void)off;
    struct pick *p = ctx;
    if (!e->inode || (e->name_len == 1 && e->name[0] == '.') ||
        (e->name_len == 2 && e->name[0] == '.' && e->name[1] == '.'))
        return 0;
    if (p->seen++ != p->want)
        return 0;
    struct inode in;
    if (inode_io(e->inode, &in, 0))
        return 0;
    to_dirent(e->name, e->name_len, &in, p->out);
    p->found = 1;
    return 1;
}

static int v_readdir(struct vfs_mount *m, const char *path, uint64_t index, struct dirent *out) {
    (void)m;
    mutex_lock(&lock);
    struct inode dir;
    int r = -ENOENT;
    if (lookup(path, &dir) && (dir.mode & S_IFDIR)) {
        struct pick p = { index, 0, out, 0 };
        each_entry(&dir, pick_fn, &p, 0);
        r = p.found;
    }
    mutex_unlock(&lock);
    return r;
}

static int v_mkdir(struct vfs_mount *m, const char *path, uint32_t uid) {
    (void)m;
    if (fs.readonly)
        return -EROFS;
    mutex_lock(&lock);
    int r = lookup(path, 0) ? -EEXIST : create(path, S_IFDIR | 0755, uid, 0) ? 0 : -EIO;
    mutex_unlock(&lock);
    return r;
}

static int v_unlink(struct vfs_mount *m, const char *path) {
    (void)m;
    if (fs.readonly)
        return -EROFS;
    mutex_lock(&lock);
    char parent[PATH_MAX];
    const char *name;
    struct inode dir, in;
    uint32_t dino = 0, ino = 0;
    int r = 0;
    if (split(path, parent, &name) || !(dino = lookup(parent, &dir)) || !(ino = lookup(path, &in)))
        r = -ENOENT;
    if (!r && (in.mode & S_IFDIR)) {
        struct count c = { 0 };
        each_entry(&in, count_fn, &c, 0);
        if (c.entries)
            r = -ENOTEMPTY;
    }
    if (!r) {
        struct del d = { name, (int)strlen(name), 0, 0 };
        dir.flags &= ~INDEX_FL;
        if (each_entry(&dir, del_fn, &d, 0) != 1)
            r = -EIO;
    }
    if (!r) {
        if (in.mode & S_IFDIR) {
            dir.links--;
            fs.gd[(ino - 1) / fs.inodes_per_group].used_dirs--;
            in.links = 0;
        } else {
            in.links--;
        }
        dir.mtime = dir.ctime = time_now();
        inode_io(dino, &dir, 1);
        if (in.links == 0) {
            truncate(&in);
            in.dtime = time_now();
            inode_io(ino, &in, 1);
            free_bit(1, ino);
        } else {
            inode_io(ino, &in, 1);
        }
        save_super();
    }
    mutex_unlock(&lock);
    return r;
}

static int v_chmod(struct vfs_mount *m, const char *path, uint32_t mode) {
    (void)m;
    mutex_lock(&lock);
    struct inode in;
    uint32_t ino = lookup(path, &in);
    if (ino) {
        in.mode = (uint16_t)((in.mode & ~0777) | (mode & 0777));
        in.ctime = time_now();
        inode_io(ino, &in, 1);
    }
    mutex_unlock(&lock);
    return ino ? 0 : -ENOENT;
}

static int v_chown(struct vfs_mount *m, const char *path, uint32_t owner) {
    (void)m;
    mutex_lock(&lock);
    struct inode in;
    uint32_t ino = lookup(path, &in);
    if (ino) {
        in.uid = (uint16_t)owner;
        in.ctime = time_now();
        inode_io(ino, &in, 1);
    }
    mutex_unlock(&lock);
    return ino ? 0 : -ENOENT;
}

static void v_unmount(struct vfs_mount *m) {
    (void)m;
    mutex_lock(&lock);
    if (!fs.readonly) {
        uint16_t state = 1;
        memcpy(fs.super + 58, &state, 2);
        save_super();
    }
    kfree(fs.gd);
    fs.gd = 0;
    mounted = 0;
    mutex_unlock(&lock);
}

static uint64_t v_used(struct vfs_mount *m) {
    (void)m;
    return (uint64_t)(fs.blocks - fs.free_blocks) * fs.bsize;
}

const struct fs_ops ext2_ops = {
    .open = v_open, .stat = v_stat, .readdir = v_readdir, .mkdir = v_mkdir, .unlink = v_unlink,
    .chmod = v_chmod, .chown = v_chown, .unmount = v_unmount, .used_bytes = v_used,
};

static uint64_t find_start(void) {
    struct gpt_part p;
    for (int i = 0; i < 8; i++)
        if (gpt_partition(i, &p) == 0 && !p.efi)
            return p.start;
    return 0;
}

int ext2_mount(void) {
    if (mounted)
        return -EBUSY;
    uint8_t sb[1024];
    fs.start = gpt_present() ? find_start() : 0;
    if (blk_read(fs.start + 2, 2, sb))
        return -EIO;
    uint16_t magic = (uint16_t)(sb[56] | sb[57] << 8);
    if (magic != MAGIC)
        return -EINVAL;
    memcpy(fs.super, sb, sizeof sb);
    fs.inodes = get32(sb);
    fs.blocks = get32(sb + 4);
    fs.free_blocks = get32(sb + 12);
    fs.free_inodes = get32(sb + 16);
    fs.first_data = get32(sb + 20);
    fs.bsize = 1024u << get32(sb + 24);
    fs.blocks_per_group = get32(sb + 32);
    fs.inodes_per_group = get32(sb + 40);
    uint32_t rev = get32(sb + 76);
    fs.inode_size = rev ? (uint32_t)(sb[88] | sb[89] << 8) : 128;
    uint32_t incompat = rev ? get32(sb + 96) : 0, ro = rev ? get32(sb + 100) : 0;
    if (fs.bsize > 4096 || !fs.blocks_per_group || !fs.inodes_per_group || fs.inode_size < 128 ||
        (incompat & ~INCOMPAT_OK)) {
        kprintf("[WARN] ext2: unsupported features (incompat %x)\n", incompat);
        return -EINVAL;
    }
    fs.readonly = (ro & ~RO_COMPAT_OK) != 0;
    fs.groups = (fs.blocks - fs.first_data + fs.blocks_per_group - 1) / fs.blocks_per_group;
    fs.gd_blocks = (fs.groups * sizeof(struct group) + fs.bsize - 1) / fs.bsize;
    fs.gd = kmalloc(fs.gd_blocks * fs.bsize);
    if (!fs.gd)
        return -ENOMEM;
    for (uint32_t i = 0; i < fs.gd_blocks; i++)
        if (read_block(fs.first_data + 1 + i, (uint8_t *)fs.gd + i * fs.bsize)) {
            kfree(fs.gd);
            return -EIO;
        }
    mounted = 1;
    kprintf("[OK] ext2: %u MB, %u KB blocks, %u groups%s\n", (uint32_t)((uint64_t)fs.blocks * fs.bsize >> 20),
            fs.bsize / 1024, fs.groups, fs.readonly ? ", read-only" : "");
    return 0;
}

int ext2_mounted(void) {
    return mounted;
}
