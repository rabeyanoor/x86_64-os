#include <fs/gpt.h>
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
#define NAME_MAX_LEN 63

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

struct lfn_state {
    char name[NAME_MAX_LEN + 1];
    uint8_t sum;
    int valid;
};

struct found {
    const char *want;
    struct lfn_state lfn_name;
    char long_name[NAME_MAX_LEN + 1];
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

static uint64_t base;

static int dev_read(uint64_t lba, uint32_t count, void *buf) {
    return blk_read(base + lba, count, buf);
}

static int dev_write(uint64_t lba, uint32_t count, const void *buf) {
    return blk_write(base + lba, count, buf);
}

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
        if (dev_write(reserved + k * fatsz + s, 1, (uint8_t *)fat + s * SECTOR_SIZE))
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
            if (dev_write(cluster_lba(c) + s, 1, zero))
                return 0;
        return c;
    }
    return 0;
}

static void free_chain(uint32_t c) {
    for (uint32_t guard = 0; !is_end(c) && guard <= nclusters; guard++) {
        uint32_t n = next_of(c);
        fat_set(c, 0);
        free_clusters++;
        c = n;
    }
}

static const char *strchr_k(const char *s, char c) {
    for (; *s; s++)
        if (*s == c)
            return s;
    return 0;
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

static void from_short(const struct raw *e, char *out) {
    int n = 0;
    int lower_base = e->ntres & 0x08, lower_ext = e->ntres & 0x10;
    for (int i = 0; i < 8 && e->name[i] != ' '; i++) {
        char c = e->name[i];
        out[n++] = lower_base && c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
    }
    if (e->name[8] != ' ') {
        out[n++] = '.';
        for (int i = 8; i < 11 && e->name[i] != ' '; i++) {
            char c = e->name[i];
            out[n++] = lower_ext && c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
        }
    }
    out[n] = 0;
    if (out[0] == 0x05)
        out[0] = (char)0xE5;
}

static int name_equal(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? *a - 'A' + 'a' : *a;
        char y = *b >= 'A' && *b <= 'Z' ? *b - 'A' + 'a' : *b;
        if (x != y)
            return 0;
    }
    return *a == *b;
}

static int has_case(const char *name, int upper) {
    for (const char *p = name; *p; p++)
        if (upper ? (*p >= 'A' && *p <= 'Z') : (*p >= 'a' && *p <= 'z'))
            return 1;
    return 0;
}

static int needs_long_name(const char *name) {
    char tmp[11];
    return to_short(name, tmp) != 0 || (has_case(name, 1) && has_case(name, 0));
}

int fat_valid_name(const char *name) {
    int n = (int)strlen(name);
    if (n == 0 || n > NAME_MAX_LEN || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return 0;
    if (name[n - 1] == '.' || name[n - 1] == ' ')
        return 0;
    for (const char *p = name; *p; p++)
        if ((unsigned char)*p < 32 || (unsigned char)*p > 126 || strchr_k("\\/:*?\"<>|", *p))
            return 0;
    return 1;
}

static uint8_t short_sum(const char name[11]) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++)
        sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + (uint8_t)name[i]);
    return sum;
}

static const int lfn_offsets[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

static void lfn_add(struct lfn_state *st, const uint8_t *e) {
    int ord = e[0] & 0x1F;
    if (e[0] & 0x40) {
        memset(st, 0, sizeof *st);
        st->valid = 1;
        st->sum = e[13];
    }
    if (!st->valid || ord < 1 || e[13] != st->sum) {
        st->valid = 0;
        return;
    }
    for (int j = 0; j < 13; j++) {
        uint16_t c = (uint16_t)(e[lfn_offsets[j]] | e[lfn_offsets[j] + 1] << 8);
        int idx = (ord - 1) * 13 + j;
        if (c == 0 || c == 0xFFFF)
            break;
        if (idx < NAME_MAX_LEN)
            st->name[idx] = c < 128 ? (char)c : '?';
    }
}

static int lfn_take(struct lfn_state *st, const struct raw *e, char *out) {
    int ok = st->valid && st->sum == short_sum(e->name) && st->name[0];
    if (ok)
        strcpy(out, st->name);
    st->valid = 0;
    return ok;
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
    if (!fsinfo || fsinfo == 0xFFFF || dev_read(fsinfo, 1, sec) || rd32(sec) != 0x41615252)
        return;
    uint32_t v[2] = { free_clusters, hint };
    memcpy(sec + 488, v, 8);
    dev_write(fsinfo, 1, sec);
}

typedef int (*dir_fn)(struct raw *e, const struct pos *p, void *ctx);

static int dir_walk(uint32_t dir, dir_fn fn, void *ctx, uint32_t *last) {
    uint32_t guard = 0;
    for (uint32_t c = dir; !is_end(c) && guard++ <= nclusters; c = next_of(c)) {
        if (last)
            *last = c;
        for (uint32_t s = 0; s < spc; s++) {
            uint64_t lba = cluster_lba(c) + s;
            if (dev_read(lba, 1, sec))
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
    if (dev_read(p->lba, 1, sec))
        return -1;
    memcpy(sec + p->off, e, sizeof *e);
    return dev_write(p->lba, 1, sec);
}

static int mark_deleted(const struct pos *p) {
    if (dev_read(p->lba, 1, sec))
        return -1;
    sec[p->off] = DELETED;
    return dev_write(p->lba, 1, sec);
}

static int find_fn(struct raw *e, const struct pos *p, void *ctx) {
    struct found *f = ctx;
    if (e->name[0] == 0)
        return 0;
    if ((uint8_t)e->name[0] == DELETED) {
        f->nlfn = 0;
        f->lfn_name.valid = 0;
        return 0;
    }
    if (e->attr == ATTR_LFN) {
        if ((uint8_t)e->name[0] & 0x40)
            f->nlfn = 0;
        if (f->nlfn < MAX_LFN)
            f->lfn[f->nlfn++] = *p;
        lfn_add(&f->lfn_name, (const uint8_t *)e);
        return 0;
    }
    char long_name[NAME_MAX_LEN + 1] = "";
    int has_long = lfn_take(&f->lfn_name, e, long_name);
    if (!(e->attr & ATTR_VOLUME)) {
        char short_name[13];
        from_short(e, short_name);
        if ((has_long && name_equal(long_name, f->want)) || name_equal(short_name, f->want)) {
            f->entry = *e;
            f->pos = *p;
            strcpy(f->long_name, has_long ? long_name : short_name);
            if (!has_long)
                f->nlfn = 0;
            f->ok = 1;
            return 1;
        }
    }
    f->nlfn = 0;
    return 0;
}

static int find_in(uint32_t dir, const char *name, struct found *f) {
    memset(f, 0, sizeof *f);
    f->want = name;
    if (dir_walk(dir, find_fn, f, 0) < 0)
        return -1;
    return f->ok ? 0 : -1;
}

static uint32_t dir_cluster(const struct raw *e) {
    uint32_t c = first_cluster(e);
    return c ? c : root;
}

static int resolve(const char *path, uint32_t *parent, char *last) {
    uint32_t dir = root;
    const char *p = path;
    while (*p == '/')
        p++;
    if (!*p)
        return 1;
    for (;;) {
        char part[NAME_MAX_LEN + 1];
        int n = 0;
        while (*p && *p != '/') {
            if (n >= NAME_MAX_LEN)
                return -1;
            part[n++] = *p++;
        }
        part[n] = 0;
        while (*p == '/')
            p++;
        if (!*p) {
            *parent = dir;
            strcpy(last, part);
            return 0;
        }
        struct found f;
        if (find_in(dir, part, &f) || !(f.entry.attr & ATTR_DIR))
            return -1;
        dir = dir_cluster(&f.entry);
    }
}

static int find_slots(uint32_t dir, int count, struct pos *out) {
    int run = 0;
    uint32_t last = dir, guard = 0;
    for (uint32_t c = dir; !is_end(c) && guard++ <= nclusters; c = next_of(c)) {
        last = c;
        for (uint32_t s = 0; s < spc; s++) {
            uint64_t lba = cluster_lba(c) + s;
            if (dev_read(lba, 1, sec))
                return -1;
            for (uint32_t i = 0; i < SECTOR_SIZE / 32; i++) {
                uint8_t first = sec[32 * i];
                if (first == 0 || first == DELETED) {
                    out[run].lba = lba;
                    out[run].off = 32 * i;
                    if (++run == count)
                        return 0;
                } else {
                    run = 0;
                }
            }
        }
    }
    while (run < count) {
        uint32_t c = alloc_cluster(last, 1);
        if (!c)
            return -1;
        last = c;
        for (uint32_t s = 0; s < spc && run < count; s++)
            for (uint32_t i = 0; i < SECTOR_SIZE / 32 && run < count; i++) {
                out[run].lba = cluster_lba(c) + s;
                out[run].off = 32 * i;
                run++;
            }
    }
    return 0;
}

static void make_short(uint32_t dir, const char *name, char out[11]) {
    memset(out, ' ', 11);
    const char *dot = 0;
    for (const char *p = name; *p; p++)
        if (*p == '.')
            dot = p;
    if (dot == name)
        dot = 0;
    int n = 0;
    for (const char *p = name; *p && p != dot && n < 6; p++) {
        char c = name_char(*p);
        if (c)
            out[n++] = c;
    }
    if (n == 0)
        out[n++] = '_';
    int e = 0;
    for (const char *p = dot ? dot + 1 : ""; *p && e < 3; p++) {
        char c = name_char(*p);
        if (c)
            out[8 + e++] = c;
    }
    for (int tail = 1; tail < 1000; tail++) {
        char digits[4];
        int d = 0;
        for (int v = tail; v; v /= 10)
            digits[d++] = (char)('0' + v % 10);
        int start = n + 1 + d > 8 ? 8 - 1 - d : n;
        out[start] = '~';
        for (int i = 0; i < d; i++)
            out[start + 1 + i] = digits[d - 1 - i];
        for (int i = start + 1 + d; i < 8; i++)
            out[i] = ' ';
        char probe[13];
        struct raw tmp;
        memcpy(tmp.name, out, 11);
        tmp.ntres = 0;
        from_short(&tmp, probe);
        struct found f;
        if (find_in(dir, probe, &f) != 0)
            return;
    }
}

static int create_entry(uint32_t dir, const char *name, struct raw *e, struct pos *at) {
    struct pos slots[MAX_LFN];
    if (!needs_long_name(name)) {
        if (find_slots(dir, 1, slots))
            return -1;
        to_short(name, e->name);
        e->ntres = has_case(name, 1) ? 0 : 0x18;
        *at = slots[0];
        return 0;
    }
    int len = (int)strlen(name);
    int parts = (len + 12) / 13;
    if (parts + 1 > MAX_LFN || find_slots(dir, parts + 1, slots))
        return -1;
    make_short(dir, name, e->name);
    e->ntres = 0;
    uint8_t sum = short_sum(e->name);
    for (int k = parts; k >= 1; k--) {
        uint8_t lfn[32];
        memset(lfn, 0, sizeof lfn);
        lfn[0] = (uint8_t)(k | (k == parts ? 0x40 : 0));
        lfn[11] = ATTR_LFN;
        lfn[13] = sum;
        for (int j = 0; j < 13; j++) {
            int idx = (k - 1) * 13 + j;
            uint16_t c = idx < len ? (uint8_t)name[idx] : idx == len ? 0 : 0xFFFF;
            lfn[lfn_offsets[j]] = c & 0xFF;
            lfn[lfn_offsets[j] + 1] = c >> 8;
        }
        if (write_entry(&slots[parts - k], (const struct raw *)lfn))
            return -1;
    }
    *at = slots[parts];
    return 0;
}

struct list_ctx {
    fat_visit fn;
    void *ctx;
    struct lfn_state lfn;
};

static int list_fn(struct raw *e, const struct pos *p, void *ctx) {
    (void)p;
    struct list_ctx *l = ctx;
    if (e->name[0] == 0 || (uint8_t)e->name[0] == DELETED) {
        l->lfn.valid = 0;
        return 0;
    }
    if (e->attr == ATTR_LFN) {
        lfn_add(&l->lfn, (const uint8_t *)e);
        return 0;
    }
    struct fat_entry out;
    int has_long = lfn_take(&l->lfn, e, out.name);
    if (e->name[0] == '.' || (e->attr & ATTR_VOLUME))
        return 0;
    if (!has_long)
        from_short(e, out.name);
    out.dir = (e->attr & ATTR_DIR) != 0;
    out.size = out.dir ? 0 : e->size;
    out.date = e->mdate;
    out.time = e->mtime;
    l->fn(&out, l->ctx);
    return 0;
}

int fat_list(const char *path, fat_visit fn, void *ctx) {
    if (!mounted)
        return -1;
    mutex_lock(&lock);
    uint32_t parent, dir = root;
    char last[NAME_MAX_LEN + 1];
    int r = resolve(path, &parent, last);
    if (r == 0) {
        struct found f;
        if (find_in(parent, last, &f) || !(f.entry.attr & ATTR_DIR))
            r = -1;
        else
            dir = dir_cluster(&f.entry);
    }
    if (r >= 0) {
        struct list_ctx l;
        memset(&l, 0, sizeof l);
        l.fn = fn;
        l.ctx = ctx;
        r = dir_walk(dir, list_fn, &l, 0) < 0 ? -1 : 0;
    }
    mutex_unlock(&lock);
    return r;
}

static int lookup(const char *path, uint32_t *parent, struct found *f) {
    char last[NAME_MAX_LEN + 1];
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
        uint32_t guard = 0;
        for (uint32_t c = first_cluster(&f.entry); !is_end(c) && (uint64_t)done < want && guard++ <= nclusters; c = next_of(c)) {
            if (dev_read(cluster_lba(c), spc, cbuf)) {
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
        if (dev_write(cluster_lba(c), spc, cbuf)) {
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
    char last[NAME_MAX_LEN + 1];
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
        if (!fat_valid_name(last))
            goto out;
        memset(&e, 0, sizeof e);
        if (create_entry(parent, last, &e, &at))
            goto out;
        e.attr = ATTR_ARCHIVE;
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
    char last[NAME_MAX_LEN + 1];
    struct found f;
    struct pos at;
    if (resolve(path, &parent, last) != 0 || find_in(parent, last, &f) == 0 || !fat_valid_name(last))
        goto out;
    struct raw named;
    memset(&named, 0, sizeof named);
    if (create_entry(parent, last, &named, &at))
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
    if (dev_write(cluster_lba(c), 1, sec))
        goto out;

    memcpy(e.name, named.name, 11);
    e.ntres = named.ntres;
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
    base = 0;
    uint64_t start, count;
    if (gpt_first_partition(&start, &count) == 0)
        base = start;
    if (!blk_present() || dev_read(0, 1, sec))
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
    if (!fat || !cbuf || dev_read(reserved, fatsz, fat)) {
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

    return 0;
}

int fat_stat(const char *path, struct fat_entry *out) {
    if (!mounted)
        return -1;
    mutex_lock(&lock);
    uint32_t parent;
    struct found f;
    int r = lookup(path, &parent, &f);
    if (r == 0) {
        strcpy(out->name, f.long_name);
        out->dir = (f.entry.attr & ATTR_DIR) != 0;
        out->size = out->dir ? 0 : f.entry.size;
        out->date = f.entry.mdate;
        out->time = f.entry.mtime;
    }
    mutex_unlock(&lock);
    return r;
}

void fat_unmount(void) {
    mutex_lock(&lock);
    mounted = 0;
    kfree(fat);
    kfree(cbuf);
    fat = 0;
    cbuf = 0;
    mutex_unlock(&lock);
}

static uint32_t fat_time(uint16_t date, uint16_t time) {
    if (!date)
        return 0;
    return time_from_date(1980 + (date >> 9), (date >> 5) & 15, date & 31,
                          time >> 11, (time >> 5) & 63, (time & 31) * 2);
}

static void to_dirent(const struct fat_entry *e, struct dirent *d) {
    memset(d, 0, sizeof *d);
    strncpy(d->name, e->name, sizeof d->name - 1);
    d->type = e->dir ? DT_DIR : DT_FILE;
    d->size = e->size;
    d->mode = 0777;
    d->uid = UID_ROOT;
    d->mtime = fat_time(e->date, e->time);
}

struct fatfile {
    char path[PATH_MAX];
    uint8_t *buf;
    uint64_t size, cap;
    int dirty;
};

static int fbuf_grow(struct fatfile *ff, uint64_t need) {
    if (need <= ff->cap)
        return 0;
    uint64_t cap = ff->cap ? ff->cap : 512;
    while (cap < need)
        cap *= 2;
    uint8_t *b = kmalloc(cap);
    if (!b)
        return -ENOMEM;
    if (ff->buf) {
        memcpy(b, ff->buf, ff->size);
        kfree(ff->buf);
    }
    ff->buf = b;
    ff->cap = cap;
    return 0;
}

static int64_t ff_read(struct file *f, void *buf, uint64_t n) {
    struct fatfile *ff = f->priv;
    if (f->pos >= ff->size)
        return 0;
    if (n > ff->size - f->pos)
        n = ff->size - f->pos;
    memcpy(buf, ff->buf + f->pos, n);
    f->pos += n;
    return n;
}

static int64_t ff_write(struct file *f, const void *buf, uint64_t n) {
    struct fatfile *ff = f->priv;
    if (f->flags & O_APPEND)
        f->pos = ff->size;
    if (fbuf_grow(ff, f->pos + n))
        return -ENOSPC;
    if (f->pos > ff->size)
        memset(ff->buf + ff->size, 0, f->pos - ff->size);
    memcpy(ff->buf + f->pos, buf, n);
    f->pos += n;
    if (f->pos > ff->size)
        ff->size = f->pos;
    ff->dirty = 1;
    return n;
}

static void ff_close(struct file *f) {
    struct fatfile *ff = f->priv;
    if (ff->dirty && fat_write(ff->path, ff->buf, ff->size))
        kprintf("fat32: could not save %s\n", ff->path);
    kfree(ff->buf);
    kfree(ff);
}

static int64_t ff_size(struct file *f) {
    struct fatfile *ff = f->priv;
    return ff->size;
}

static const struct file_ops fatfile_ops = { ff_read, ff_write, ff_close, ff_size, 0 };

static const char *base_name(const char *path) {
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '/')
            b = p + 1;
    return b;
}

static int v_open(struct vfs_mount *m, const char *path, int flags, uint32_t uid, struct file *f) {
    (void)m;
    (void)uid;
    struct fat_entry e;
    int exists = fat_stat(path, &e) == 0;
    if (exists && e.dir)
        return -EISDIR;
    if (!exists) {
        if (!(flags & O_CREATE))
            return -ENOENT;
        if (!fat_valid_name(base_name(path)))
            return -EINVAL;
        if (fat_write(path, 0, 0))
            return -EIO;
    }
    struct fatfile *ff = kzalloc(sizeof *ff);
    if (!ff)
        return -ENOMEM;
    strncpy(ff->path, path, sizeof ff->path - 1);
    if (exists && !(flags & O_TRUNC) && e.size) {
        if (fbuf_grow(ff, e.size) || fat_read(path, ff->buf, e.size) != (int64_t)e.size) {
            kfree(ff->buf);
            kfree(ff);
            return -EIO;
        }
        ff->size = e.size;
    }
    if (exists && (flags & O_TRUNC))
        ff->dirty = 1;
    f->ops = &fatfile_ops;
    f->priv = ff;
    return 0;
}

static int v_stat(struct vfs_mount *m, const char *path, struct dirent *out) {
    (void)m;
    if (strcmp(path, "/") == 0) {
        memset(out, 0, sizeof *out);
        strcpy(out->name, "/");
        out->type = DT_DIR;
        out->mode = 0777;
        return 0;
    }
    struct fat_entry e;
    if (fat_stat(path, &e))
        return -ENOENT;
    to_dirent(&e, out);
    if (strncmp(path, "/x86_64-os", 10) == 0 && (path[10] == 0 || path[10] == '/'))
        out->mode = 0700;
    return 0;
}

struct pick_ctx {
    uint64_t want, seen;
    struct dirent *out;
    int found;
};

static void pick_fn(const struct fat_entry *e, void *ctx) {
    struct pick_ctx *c = ctx;
    if (c->seen++ == c->want) {
        to_dirent(e, c->out);
        c->found = 1;
    }
}

static int v_readdir(struct vfs_mount *m, const char *path, uint64_t index, struct dirent *out) {
    (void)m;
    struct pick_ctx c = { index, 0, out, 0 };
    if (fat_list(path, pick_fn, &c))
        return -ENOENT;
    return c.found;
}

static int v_mkdir(struct vfs_mount *m, const char *path, uint32_t uid) {
    (void)m;
    (void)uid;
    if (!fat_valid_name(base_name(path)))
        return -EINVAL;
    return fat_mkdir(path) ? -EIO : 0;
}

static int v_unlink(struct vfs_mount *m, const char *path) {
    (void)m;
    struct fat_entry e;
    if (fat_stat(path, &e))
        return -ENOENT;
    return fat_remove(path) ? (e.dir ? -ENOTEMPTY : -EIO) : 0;
}

static void v_unmount(struct vfs_mount *m) {
    (void)m;
    fat_unmount();
}

static uint64_t v_used(struct vfs_mount *m) {
    (void)m;
    return (fat_total_kb() - fat_free_kb()) * 1024;
}

const struct fs_ops fat32_ops = {
    .open = v_open, .stat = v_stat, .readdir = v_readdir, .mkdir = v_mkdir,
    .unlink = v_unlink, .chmod = 0, .unmount = v_unmount, .used_bytes = v_used,
};
