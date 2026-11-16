#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/session.h>
#include <gui/notification.h>
#include <gui/ui.h>
#include <drivers/serial.h>
#include <fs/vfs.h>
#include <mm/heap.h>
#include <lib/printf.h>
#include <lib/string.h>

#define SIDE_W     230
#define MAX_TARS   16
#define MAX_ITEMS  64
#define MAX_TAR    (32 * 1024 * 1024)
#define ROW_H      20

struct item {
    char name[100];
    uint64_t size;
    int dir;
};

static struct window *win;
static char tars[MAX_TARS][PATH_MAX];
static int tar_count, selected = -1, source;
static struct item items[MAX_ITEMS];
static int item_count, item_total;
static char message[120];

static const char *const sources[] = { "Documents", "Pictures", "Desktop", "Music" };
#define SOURCES (int)(sizeof sources / sizeof *sources)

static void say(const char *text) {
    strncpy(message, text, sizeof message - 1);
    char line[160];
    ksnprintf(line, sizeof line, "archive: %s\n", text);
    serial_write(line);
}

static uint64_t octal(const char *s, int len) {
    uint64_t v = 0;
    for (int i = 0; i < len && s[i] >= '0' && s[i] <= '7'; i++)
        v = v * 8 + (uint64_t)(s[i] - '0');
    return v;
}

static void put_octal(char *dst, int len, uint64_t v) {
    dst[len - 1] = 0;
    for (int i = len - 2; i >= 0; i--) {
        dst[i] = (char)('0' + (v & 7));
        v >>= 3;
    }
}

static uint8_t *load(const char *path, uint64_t *size) {
    struct dirent st;
    if (vfs_stat(path, &st) || st.type != DT_FILE || st.size > MAX_TAR)
        return 0;
    uint8_t *d = kmalloc(st.size + 1);
    struct file *f = d ? vfs_open(path, O_READ) : 0;
    if (!f) {
        kfree(d);
        return 0;
    }
    uint64_t got = 0;
    int64_t n;
    while (got < st.size && (n = vfs_read(f, d + got, st.size - got)) > 0)
        got += (uint64_t)n;
    vfs_close(f);
    *size = got;
    return d;
}

static int ends_with_tar(const char *name) {
    uint64_t n = strlen(name);
    return n > 4 && strcmp(name + n - 4, ".tar") == 0;
}

static void find_tars(const char *dir) {
    struct dirent d;
    for (int i = 0; vfs_readdir(dir, i, &d) == 1 && tar_count < MAX_TARS; i++)
        if (d.type == DT_FILE && ends_with_tar(d.name))
            ksnprintf(tars[tar_count++], PATH_MAX, "%s/%s", dir, d.name);
}

static void list_archive(void) {
    item_count = item_total = 0;
    if (selected < 0)
        return;
    uint64_t n;
    uint8_t *d = load(tars[selected], &n);
    if (!d) {
        say("cannot read the archive");
        return;
    }
    for (uint64_t off = 0; off + 512 <= n && d[off];) {
        const char *h = (const char *)d + off;
        uint64_t size = octal(h + 124, 12);
        if (item_count < MAX_ITEMS) {
            struct item *it = &items[item_count++];
            memcpy(it->name, h, 99);
            it->name[99] = 0;
            it->size = size;
            it->dir = h[156] == '5';
        }
        item_total++;
        off += 512 + (size + 511) / 512 * 512;
    }
    kfree(d);
}

static void refresh(void) {
    char keep[PATH_MAX];
    strcpy(keep, selected >= 0 ? tars[selected] : "");
    tar_count = 0;
    char dir[PATH_MAX];
    find_tars(session_home());
    ksnprintf(dir, sizeof dir, "%s/Documents", session_home());
    find_tars(dir);
    ksnprintf(dir, sizeof dir, "%s/Downloads", session_home());
    find_tars(dir);
    selected = -1;
    for (int i = 0; i < tar_count; i++)
        if (strcmp(tars[i], keep) == 0)
            selected = i;
    if (selected < 0 && tar_count)
        selected = 0;
    list_archive();
}

static int safe_name(const char *name) {
    if (name[0] == '/' || !name[0])
        return 0;
    for (const char *p = name; *p; p++)
        if (p[0] == '.' && p[1] == '.' && (p == name || p[-1] == '/') && (p[2] == '/' || p[2] == 0))
            return 0;
    return 1;
}

static void make_parents(const char *path) {
    char dir[PATH_MAX];
    strncpy(dir, path, sizeof dir - 1);
    dir[sizeof dir - 1] = 0;
    for (char *p = dir + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
            vfs_mkdir(dir, session_uid());
            *p = '/';
        }
}

static void extract(void) {
    if (selected < 0) {
        say("choose an archive first");
        return;
    }
    uint64_t n;
    uint8_t *d = load(tars[selected], &n);
    if (!d) {
        say("cannot read the archive");
        return;
    }
    char base[PATH_MAX];
    if (strlen(tars[selected]) + 7 >= sizeof base) {
        kfree(d);
        say("the archive path is too long");
        return;
    }
    strcpy(base, tars[selected]);
    strcpy(base + strlen(base) - 4, "-extracted");
    vfs_mkdir(base, session_uid());
    int files = 0, skipped = 0, failed = 0;
    for (uint64_t off = 0; off + 512 <= n && d[off];) {
        const char *h = (const char *)d + off;
        uint64_t size = octal(h + 124, 12);
        char name[101], path[PATH_MAX];
        memcpy(name, h, 100);
        name[100] = 0;
        char *rel = name;
        while (rel[0] == '.' && rel[1] == '/')
            rel += 2;
        if (off + 512 + size > n)
            break;
        if (!safe_name(rel) || strlen(base) + strlen(rel) + 2 > sizeof path) {
            skipped++;
        } else if (h[156] == '5') {
            ksnprintf(path, sizeof path, "%s/%s", base, rel);
            make_parents(path);
            vfs_mkdir(path, session_uid());
        } else if (h[156] == '0' || h[156] == 0) {
            ksnprintf(path, sizeof path, "%s/%s", base, rel);
            make_parents(path);
            struct file *f;
            if (vfs_open_as(path, O_CREATE | O_TRUNC | O_WRITE, session_uid(), &f) == 0) {
                failed += vfs_write(f, d + off + 512, size) != (int64_t)size;
                vfs_close(f);
                files++;
            } else {
                failed++;
            }
        }
        off += 512 + (size + 511) / 512 * 512;
    }
    kfree(d);
    char text[120];
    ksnprintf(text, sizeof text, "extracted %d files to %s%s", files, base, failed || skipped ? " (some skipped)" : "");
    say(text);
    notify("Extracted %d files", files);
}

struct packer {
    uint8_t *out;
    uint64_t pos, max;
    int files;
    int overflow;
};

static void header(struct packer *p, const char *name, uint64_t size, int dir) {
    if (p->pos + 512 > p->max) {
        p->overflow = 1;
        return;
    }
    char *h = (char *)p->out + p->pos;
    memset(h, 0, 512);
    strncpy(h, name, 99);
    put_octal(h + 100, 8, dir ? 0755 : 0644);
    put_octal(h + 108, 8, session_uid());
    put_octal(h + 116, 8, session_uid());
    put_octal(h + 124, 12, size);
    put_octal(h + 136, 12, 0);
    h[156] = dir ? '5' : '0';
    memcpy(h + 257, "ustar", 6);
    memcpy(h + 263, "00", 2);
    memset(h + 148, ' ', 8);
    uint32_t sum = 0;
    for (int i = 0; i < 512; i++)
        sum += (uint8_t)h[i];
    put_octal(h + 148, 7, sum);
    h[155] = ' ';
    p->pos += 512;
}

static void pack(struct packer *p, const char *path, const char *rel, int depth) {
    struct dirent d;
    for (int i = 0; vfs_readdir(path, i, &d) == 1 && !p->overflow; i++) {
        char child[PATH_MAX], name[PATH_MAX];
        ksnprintf(child, sizeof child, "%s/%s", path, d.name);
        ksnprintf(name, sizeof name, "%s/%s", rel, d.name);
        if (strlen(name) > 98)
            continue;
        if (d.type == DT_DIR && depth < 8) {
            char dirname[PATH_MAX];
            ksnprintf(dirname, sizeof dirname, "%s/", name);
            header(p, dirname, 0, 1);
            pack(p, child, name, depth + 1);
        } else if (d.type == DT_FILE) {
            uint64_t blocks = (d.size + 511) / 512 * 512;
            if (p->pos + 512 + blocks > p->max) {
                p->overflow = 1;
                return;
            }
            header(p, name, d.size, 0);
            struct file *f = vfs_open(child, O_READ);
            uint64_t got = 0;
            int64_t n;
            while (f && got < d.size && (n = vfs_read(f, p->out + p->pos + got, d.size - got)) > 0)
                got += (uint64_t)n;
            if (f)
                vfs_close(f);
            memset(p->out + p->pos + got, 0, blocks - got);
            p->pos += blocks;
            p->files++;
        }
    }
}

static void create(void) {
    char folder[PATH_MAX], target[PATH_MAX];
    ksnprintf(folder, sizeof folder, "%s/%s", session_home(), sources[source]);
    ksnprintf(target, sizeof target, "%s/%s.tar", session_home(), sources[source]);
    struct packer p = { kzalloc(4 * 1024 * 1024), 0, 4 * 1024 * 1024 - 1024, 0, 0 };
    if (!p.out) {
        say("not enough memory");
        return;
    }
    char top[32];
    ksnprintf(top, sizeof top, "%s/", sources[source]);
    header(&p, top, 0, 1);
    pack(&p, folder, sources[source], 0);
    if (p.overflow) {
        kfree(p.out);
        say("the folder is larger than 4 MB");
        return;
    }
    p.pos += 1024;
    struct file *f;
    int r = vfs_open_as(target, O_CREATE | O_TRUNC | O_WRITE, session_uid(), &f);
    if (r == 0) {
        r = vfs_write(f, p.out, p.pos) == (int64_t)p.pos ? 0 : -1;
        vfs_close(f);
    }
    kfree(p.out);
    char text[120];
    ksnprintf(text, sizeof text, r ? "could not write %s" : "created %s with %d files", target, p.files);
    say(text);
    if (!r)
        notify("Created %s.tar", sources[source]);
    refresh();
    for (int i = 0; i < tar_count; i++)
        if (strcmp(tars[i], target) == 0)
            selected = i;
    list_archive();
}

static const char *base_name(const char *path) {
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '/')
            b = p + 1;
    return b;
}

static void archive_draw(struct window *w, struct surface *s, int x, int y) {
    ui_background(s, x, y, w->w, w->h);
    ui_sidebar(s, x, y, SIDE_W, w->h);
    gfx_text(s, x + 16, y + 14, "Archives", UI_TEXT);
    if (!tar_count)
        gfx_text(s, x + 16, y + 46, "No .tar files found", UI_DIM);
    for (int i = 0; i < tar_count && i < 9; i++)
        ui_side_item(s, x, y + 44 + i * 30, SIDE_W, base_name(tars[i]), 0xF0B43C, i == selected);
    gfx_text(s, x + 16, y + w->h - 150, "New archive from", UI_DIM);
    for (int i = 0; i < SOURCES; i++)
        ui_radio(s, x + 16, y + w->h - 126 + i * 22, sources[i], i == source, 1);
    ui_button(s, x + 16, y + w->h - 36, SIDE_W - 32, 28, "Create Archive", 1);
    int px = x + SIDE_W + 20, pw = w->w - SIDE_W - 40;
    char line[160];
    if (selected >= 0) {
        ksnprintf(line, sizeof line, "%s  (%d entries)", base_name(tars[selected]), item_total);
        ui_section(s, px, y + 14, pw, line);
        for (int i = 0; i < item_count && y + 50 + i * ROW_H < y + w->h - 80; i++) {
            int ry = y + 50 + i * ROW_H;
            if (items[i].dir) {
                ui_folder(s, px, ry, 16);
            } else {
                ui_file(s, px, ry, 16);
            }
            ui_text_fit(s, px + 24, ry, pw - 120, items[i].name, UI_TEXT);
            if (!items[i].dir) {
                ksnprintf(line, sizeof line, "%lu B", items[i].size);
                gfx_text(s, px + pw - gfx_text_width(line), ry, line, UI_DIM);
            }
        }
        ui_button(s, px + pw - 140, y + w->h - 40, 140, 30, "Extract Here", 1);
    } else {
        ui_section(s, px, y + 14, pw, "Archive Manager");
        gfx_text(s, px, y + 50, "Open a .tar file from Files, or create one", UI_DIM);
        gfx_text(s, px, y + 70, "from a folder on the left.", UI_DIM);
    }
    if (message[0])
        ui_text_fit(s, px, y + w->h - 66, pw, message, UI_DIM);
}

static void archive_click(struct window *w, int x, int y) {
    if (x < SIDE_W) {
        for (int i = 0; i < tar_count && i < 9; i++)
            if (ui_hit(x, y, 0, 44 + i * 30, SIDE_W, 28)) {
                selected = i;
                list_archive();
            }
        for (int i = 0; i < SOURCES; i++)
            if (ui_hit(x, y, 16, w->h - 128 + i * 22, SIDE_W - 32, 20))
                source = i;
        if (ui_hit(x, y, 16, w->h - 36, SIDE_W - 32, 28))
            create();
        return;
    }
    int pw = w->w - SIDE_W - 40;
    if (selected >= 0 && ui_hit(x, y, SIDE_W + 20 + pw - 140, w->h - 40, 140, 30))
        extract();
}

void archive_open(const char *path) {
    message[0] = 0;
    refresh();
    if (path) {
        int found = -1;
        for (int i = 0; i < tar_count; i++)
            if (strcmp(tars[i], path) == 0)
                found = i;
        if (found < 0 && tar_count < MAX_TARS) {
            strncpy(tars[tar_count], path, PATH_MAX - 1);
            found = tar_count++;
        }
        selected = found;
        list_archive();
    }
    if (win)
        wm_show(win);
}

void archive_launch(void) {
    archive_open(0);
}

struct window *archive_create(int x, int y) {
    win = wm_create("Archive Manager", x, y, 640, 420);
    win->draw = archive_draw;
    win->click = archive_click;
    win->resizable = 0;
    return win;
}
