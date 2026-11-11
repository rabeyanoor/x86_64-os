#include <fs/fat32.h>
#include <drivers/virtio_blk.h>
#include <drivers/rtc.h>
#include <mm/heap.h>
#include <sync/sync.h>
#include <lib/string.h>
#include <kernel/printk.h>

#define ATTR_DIR     0x10
#define ATTR_VOLUME  0x08
#define ATTR_ARCHIVE 0x20
#define ATTR_LFN     0x0F
#define END_CHAIN    0x0FFFFFFF
#define DELETED      0xE5
#define MAX_LFN      20

struct raw {
    char name[11];
    uint8_t attr, ntres, ctime_tenth;
    uint16_t ctime, cdate, adate, hi, mtime, mdate, lo;
    uint32_t size;
} __attribute__((packed));

struct pos {
    uint64_t lba;
    uint32_t off;
};

struct found {
    char name[11];
    struct raw entry;
    struct pos pos;
    struct pos lfn[MAX_LFN];
    int nlfn;
    int ok;
};

static mutex_t lock;
static int mounted;
static uint32_t spc, reserved, nfats, fatsz, root, nclusters, cbytes, fsinfo;
static uint64_t data_lba;
static uint32_t *fat;
static uint32_t free_clusters, hint = 2;
static uint8_t sec[SECTOR_SIZE];
static const uint8_t zero[SECTOR_SIZE];
static uint8_t *cbuf;

static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (uint32_t)rd16(p + 2) << 16; }

static uint64_t cluster_lba(uint32_t c) { return data_lba + (uint64_t)(c - 2) * spc; }
static uint32_t next_of(uint32_t c) { return fat[c] & 0x0FFFFFFF; }
static int is_end(uint32_t c) { return c < 2 || c >= 0x0FFFFFF8 || c >= nclusters + 2; }
static uint32_t first_cluster(const struct raw *e) { return (uint32_t)e->hi << 16 | e->lo; }

static int fat_set(uint32_t c, uint32_t v) {
    fat[c] = (fat[c] & 0xF0000000) | (v & 0x0FFFFFFF);
    uint32_t s = c * 4 / SECTOR_SIZE;
    for (uint32_t k = 0; k < nfats; k++)
        if (blk_write(reserved + k * fatsz + s, 1, (uint8_t *)fat + s * SECTOR_SIZE))
            return -1;
    return 0;
}

static uint32_t alloc_cluster(uint32_t prev, int clear) {
    for (uint32_t n = 0; n < nclusters; n++) {
        uint32_t c = 2 + (hint - 2 + n) % nclusters;
        if (next_of(c) != 0)
            continue;
        if (fat_set(c, END_CHAIN) || (prev && fat_set(prev, c)))
            return 0;
        free_clusters--;
        hint = c;
        for (uint32_t s = 0; clear && s < spc; s++)
            if (blk_write(cluster_lba(c) + s, 1, zero))
                return 0;
        return c;
    }
    return 0;
}

static void free_chain(uint32_t c) {
    while (!is_end(c)) {
        uint32_t n = next_of(c);
        fat_set(c, 0);
        free_clusters++;
        c = n;
    }
}

static char name_char(char c) {
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 'A';
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
        return c;
    for (const char *ok = "_-~!#$%&'()@^{}"; *ok; ok++)
        if (c == *ok)
            return c;
    return 0;
}

static int to_short(const char *name, char out[11]) {
    memset(out, ' ', 11);
    if (!name[0] || name[0] == '.')
        return -1;
    const char *dot = 0;
    for (const char *p = name; *p; p++) {
        if (*p == '.') {
            if (dot)
                return -1;
            dot = p;
        }
    }
    int base = dot ? dot - name : (int)strlen(name);
    int ext = dot ? (int)strlen(dot + 1) : 0;
    if (base < 1 || base > 8 || ext > 3 || (dot && ext == 0))
        return -1;
    for (int i = 0; i < base; i++)
        if (!(out[i] = name_char(name[i])))
            return -1;
    for (int i = 0; i < ext; i++)
        if (!(out[8 + i] = name_char(dot[1 + i])))
            return -1;
    return 0;
}

static void from_short(const char raw[11], char *out) {
    int n = 0;
    for (int i = 0; i < 8 && raw[i] != ' '; i++)
        out[n++] = raw[i] >= 'A' && raw[i] <= 'Z' ? raw[i] - 'A' + 'a' : raw[i];
    if (raw[8] != ' ') {
        out[n++] = '.';
        for (int i = 8; i < 11 && raw[i] != ' '; i++)
            out[n++] = raw[i] >= 'A' && raw[i] <= 'Z' ? raw[i] - 'A' + 'a' : raw[i];
    }
    out[n] = 0;
    if (out[0] == 0x05)
        out[0] = (char)0xE5;
}

int fat_valid_name(const char *name) {
    char tmp[11];
    for (const char *p = name; *p; p++)
        if (*p >= 'A' && *p <= 'Z')
            return 0;
    return to_short(name, tmp) == 0;
}

static void stamp(struct raw *e, int created) {
    struct rtc_time t;
    rtc_local(&t);
    uint16_t date = (uint16_t)((t.year - 1980) << 9 | t.month << 5 | t.day);
    uint16_t time = (uint16_t)(t.hour << 11 | t.minute << 5 | t.second / 2);
    if (created) {
        e->cdate = date;
        e->ctime = time;
    }
    e->mdate = e->adate = date;
    e->mtime = time;
}

static void update_fsinfo(void) {
    if (!fsinfo || fsinfo == 0xFFFF || blk_read(fsinfo, 1, sec) || rd32(sec) != 0x41615252)
        return;
    uint32_t v[2] = { free_clusters, hint };
    memcpy(sec + 488, v, 8);
    blk_write(fsinfo, 1, sec);
}

typedef int (*dir_fn)(struct raw *e, const struct pos *p, void *ctx);

static int dir_walk(uint32_t dir, dir_fn fn, void *ctx, uint32_t *last) {
    for (uint32_t c = dir; !is_end(c); c = next_of(c)) {
        if (last)
            *last = c;
        for (uint32_t s = 0; s < spc; s++) {
            uint64_t lba = cluster_lba(c) + s;
            if (blk_read(lba, 1, sec))
                return -1;
            for (uint32_t i = 0; i < SECTOR_SIZE / 32; i++) {
                struct raw *e = (struct raw *)(sec + 32 * i);
                struct pos p = { lba, 32 * i };
                int r = fn(e, &p, ctx);
                if (r)
                    return r;
                if (e->name[0] == 0)
                    return 0;
            }
        }
    }
    return 0;
}

static int write_entry(const struct pos *p, const struct raw *e) {
    if (blk_read(p->lba, 1, sec))
        return -1;
    memcpy(sec + p->off, e, sizeof *e);
    return blk_write(p->lba, 1, sec);
}

static int mark_deleted(const struct pos *p) {
    if (blk_read(p->lba, 1, sec))
        return -1;
    sec[p->off] = DELETED;
    return blk_write(p->lba, 1, sec);
}

static int find_fn(struct raw *e, const struct pos *p, void *ctx) {
    struct found *f = ctx;
    if (e->name[0] == 0)
        return 0;
    if ((uint8_t)e->name[0] == DELETED) {
        f->nlfn = 0;
        return 0;
    }
    if (e->attr == ATTR_LFN) {
        if (f->nlfn < MAX_LFN)
            f->lfn[f->nlfn++] = *p;
        return 0;
    }
    if (!(e->attr & ATTR_VOLUME) && memcmp(e->name, f->name, 11) == 0) {
        f->entry = *e;
        f->pos = *p;
        f->ok = 1;
        return 1;
    }
    f->nlfn = 0;
    return 0;
}

static int find_in(uint32_t dir, const char name[11], struct found *f) {
    memset(f, 0, sizeof *f);
    memcpy(f->name, name, 11);
    if (dir_walk(dir, find_fn, f, 0) < 0)
        return -1;
    return f->ok ? 0 : -1;
}

static uint32_t dir_cluster(const struct raw *e) {
    uint32_t c = first_cluster(e);
    return c ? c : root;
}

static int resolve(const char *path, uint32_t *parent, char last[11]) {
    uint32_t dir = root;
    const char *p = path;
    while (*p == '/')
        p++;
    if (!*p)
        return 1;
    for (;;) {
        char part[64];
        int n = 0;
        while (*p && *p != '/' && n < 63)
            part[n++] = *p++;
        part[n] = 0;
        while (*p == '/')
            p++;
        char shortname[11];
        if (to_short(part, shortname))
            return -1;
        if (!*p) {
            *parent = dir;
            memcpy(last, shortname, 11);
            return 0;
        }
        struct found f;
        if (find_in(dir, shortname, &f) || !(f.entry.attr & ATTR_DIR))
            return -1;
        dir = dir_cluster(&f.entry);
    }
}

static int slot_fn(struct raw *e, const struct pos *p, void *ctx) {
    if (e->name[0] == 0 || (uint8_t)e->name[0] == DELETED) {
        *(struct pos *)ctx = *p;
        return 1;
    }
    return 0;
}

static int find_slot(uint32_t dir, struct pos *out) {
    uint32_t last = dir;
    int r = dir_walk(dir, slot_fn, out, &last);
    if (r == 1)
        return 0;
    if (r < 0)
        return -1;
    uint32_t c = alloc_cluster(last, 1);
    if (!c)
        return -1;
    out->lba = cluster_lba(c);
    out->off = 0;
    return 0;
}

struct list_ctx {
    fat_visit fn;
    void *ctx;
};

static int list_fn(struct raw *e, const struct pos *p, void *ctx) {
    (void)p;
    struct list_ctx *l = ctx;
    if (e->name[0] == 0 || (uint8_t)e->name[0] == DELETED || e->name[0] == '.')
        return 0;
    if (e->attr == ATTR_LFN || (e->attr & ATTR_VOLUME))
        return 0;
    struct fat_entry out;
    from_short(e->name, out.name);
    out.dir = (e->attr & ATTR_DIR) != 0;
    out.size = out.dir ? 0 : e->size;
    l->fn(&out, l->ctx);
    return 0;
}

int fat_list(const char *path, fat_visit fn, void *ctx) {
    if (!mounted)
        return -1;
    mutex_lock(&lock);
    uint32_t parent, dir = root;
    char last[11];
    int r = resolve(path, &parent, last);
    if (r == 0) {
        struct found f;
        if (find_in(parent, last, &f) || !(f.entry.attr & ATTR_DIR))
            r = -1;
        else
            dir = dir_cluster(&f.entry);
    }
    if (r >= 0) {
        struct list_ctx l = { fn, ctx };
        r = dir_walk(dir, list_fn, &l, 0) < 0 ? -1 : 0;
    }
    mutex_unlock(&lock);
    return r;
}

static int lookup(const char *path, uint32_t *parent, struct found *f) {
    char last[11];
    if (resolve(path, parent, last) != 0)
        return -1;
    return find_in(*parent, last, f);
}

int64_t fat_read(const char *path, void *buf, uint64_t max) {
    if (!mounted)
        return -1;
    mutex_lock(&lock);
    uint32_t parent;
    struct found f;
    int64_t done = -1;
    if (lookup(path, &parent, &f) == 0 && !(f.entry.attr & ATTR_DIR)) {
        uint64_t want = f.entry.size < max ? f.entry.size : max;
        done = 0;
        for (uint32_t c = first_cluster(&f.entry); !is_end(c) && (uint64_t)done < want; c = next_of(c)) {
            if (blk_read(cluster_lba(c), spc, cbuf)) {
                done = -1;
                break;
            }
            uint64_t n = want - done < cbytes ? want - done : cbytes;
            memcpy((uint8_t *)buf + done, cbuf, n);
            done += n;
        }
    }
    mutex_unlock(&lock);
    return done;
}

static uint32_t write_chain(const uint8_t *data, uint64_t size, int *err) {
    uint32_t first = 0, prev = 0;
    *err = 0;
    for (uint64_t done = 0; done < size; done += cbytes) {
        uint32_t c = alloc_cluster(prev, 0);
        if (!c) {
            *err = 1;
            break;
        }
        if (!first)
            first = c;
        prev = c;
        uint64_t n = size - done < cbytes ? size - done : cbytes;
        memcpy(cbuf, data + done, n);
        memset(cbuf + n, 0, cbytes - n);
        if (blk_write(cluster_lba(c), spc, cbuf)) {
            *err = 1;
            break;
        }
    }
    if (*err) {
        free_chain(first);
        return 0;
    }
    return first;
}

int fat_write(const char *path, const void *data, uint64_t size) {
    if (!mounted)
        return -1;
    mutex_lock(&lock);
    int r = -1;
    uint32_t parent;
    char last[11];
    struct found f;
    if (resolve(path, &parent, last) != 0)
        goto out;
    struct raw e;
    struct pos at;
    if (find_in(parent, last, &f) == 0) {
        if (f.entry.attr & ATTR_DIR)
            goto out;
        e = f.entry;
        at = f.pos;
        free_chain(first_cluster(&e));
    } else {
        if (find_slot(parent, &at))
            goto out;
        memset(&e, 0, sizeof e);
        memcpy(e.name, last, 11);
        e.attr = ATTR_ARCHIVE;
        e.ntres = 0x18;
        stamp(&e, 1);
    }
    int err;
    uint32_t first = write_chain(data, size, &err);
    e.hi = first >> 16;
    e.lo = first & 0xFFFF;
    e.size = err ? 0 : (uint32_t)size;
    stamp(&e, 0);
    r = write_entry(&at, &e) || err ? -1 : 0;
    update_fsinfo();
out:
    mutex_unlock(&lock);
    return r;
}

int fat_mkdir(const char *path) {
    if (!mounted)
        return -1;
    mutex_lock(&lock);
    int r = -1;
    uint32_t parent;
    char last[11];
    struct found f;
    struct pos at;
    if (resolve(path, &parent, last) != 0 || find_in(parent, last, &f) == 0 || find_slot(parent, &at))
        goto out;
    uint32_t c = alloc_cluster(0, 1);
    if (!c)
        goto out;
    struct raw e;
    memset(&e, 0, sizeof e);
    e.attr = ATTR_DIR;
    stamp(&e, 1);

    memset(sec, 0, sizeof sec);
    struct raw *dot = (struct raw *)sec;
    *dot = e;
    memcpy(dot->name, ".          ", 11);
    dot->hi = c >> 16;
    dot->lo = c & 0xFFFF;
    struct raw *dotdot = dot + 1;
    *dotdot = e;
    memcpy(dotdot->name, "..         ", 11);
    uint32_t up = parent == root ? 0 : parent;
    dotdot->hi = up >> 16;
    dotdot->lo = up & 0xFFFF;
    if (blk_write(cluster_lba(c), 1, sec))
        goto out;

    memcpy(e.name, last, 11);
    e.hi = c >> 16;
    e.lo = c & 0xFFFF;
    r = write_entry(&at, &e);
    update_fsinfo();
out:
    mutex_unlock(&lock);
    return r;
}

static int empty_fn(struct raw *e, const struct pos *p, void *ctx) {
    (void)p;
    if (e->name[0] == 0 || (uint8_t)e->name[0] == DELETED || e->name[0] == '.')
        return 0;
    if (e->attr == ATTR_LFN || (e->attr & ATTR_VOLUME))
        return 0;
    *(int *)ctx = 0;
    return 1;
}

int fat_remove(const char *path) {
    if (!mounted)
        return -1;
    mutex_lock(&lock);
    int r = -1;
    uint32_t parent;
    struct found f;
    if (lookup(path, &parent, &f) != 0)
        goto out;
    if (f.entry.attr & ATTR_DIR) {
        int empty = 1;
        if (dir_walk(dir_cluster(&f.entry), empty_fn, &empty, 0) < 0 || !empty)
            goto out;
    }
    free_chain(first_cluster(&f.entry));
    r = mark_deleted(&f.pos);
    for (int i = 0; i < f.nlfn && r == 0; i++)
        r = mark_deleted(&f.lfn[i]);
    update_fsinfo();
out:
    mutex_unlock(&lock);
    return r;
}

int fat_mounted(void) {
    return mounted;
}

uint64_t fat_total_kb(void) {
    return mounted ? (uint64_t)nclusters * cbytes / 1024 : 0;
}

uint64_t fat_free_kb(void) {
    return mounted ? (uint64_t)free_clusters * cbytes / 1024 : 0;
}

int fat_mount(void) {
    if (!blk_present() || blk_read(0, 1, sec))
        return -1;
    if (sec[510] != 0x55 || sec[511] != 0xAA)
        return -1;
    uint32_t bps = rd16(sec + 11);
    spc = sec[13];
    reserved = rd16(sec + 14);
    nfats = sec[16];
    uint32_t root_entries = rd16(sec + 17);
    uint32_t total = rd16(sec + 19) ? rd16(sec + 19) : rd32(sec + 32);
    uint32_t fatsz16 = rd16(sec + 22);
    fatsz = rd32(sec + 36);
    root = rd32(sec + 44);
    fsinfo = rd16(sec + 48);
    if (bps != SECTOR_SIZE || !spc || !nfats || root_entries || fatsz16 || !fatsz || root < 2)
        return -1;
    data_lba = reserved + (uint64_t)nfats * fatsz;
    if (total <= data_lba)
        return -1;
    nclusters = (total - data_lba) / spc;
    if (nclusters > fatsz * (SECTOR_SIZE / 4) - 2)
        nclusters = fatsz * (SECTOR_SIZE / 4) - 2;
    cbytes = spc * SECTOR_SIZE;

    fat = kmalloc((uint64_t)fatsz * SECTOR_SIZE);
    cbuf = kmalloc(cbytes);
    if (!fat || !cbuf || blk_read(reserved, fatsz, fat)) {
        kfree(fat);
        kfree(cbuf);
        return -1;
    }
    free_clusters = 0;
    for (uint32_t c = 2; c < nclusters + 2; c++)
        if (next_of(c) == 0)
            free_clusters++;

    update_fsinfo();
    mounted = 1;
    kprintf("[OK] FAT32 volume mounted at /disk (%lu MB, %lu MB free)\n",
            fat_total_kb() / 1024, fat_free_kb() / 1024);
    return 0;
}
