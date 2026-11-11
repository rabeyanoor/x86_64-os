#include <gui/apps.h>
#include <gui/wm.h>
#include <fs/vfs.h>
#include <mm/pmm.h>
#include <mm/heap.h>
#include <drivers/pit.h>
#include <lib/string.h>
#include <lib/kprintf.h>

#define ROW_H 18
#define LIST_TOP 26

struct files {
    char path[96];
    int selected;
    char info[64];
};

static int files_count(struct files *f) {
    struct dirent d;
    int n = 0;
    while (vfs_readdir(f->path, n, &d) == 1)
        n++;
    return n;
}

static void files_draw(struct window *w, struct surface *s, int x, int y) {
    struct files *f = w->data;
    gfx_fill(s, x, y, w->w, LIST_TOP - 4, rgb(225, 230, 238));
    gfx_text(s, x + 6, y + 3, f->path, rgb(30, 40, 60));
    int row = 0;
    if (strcmp(f->path, "/") != 0) {
        gfx_text(s, x + 10, y + LIST_TOP, "..", rgb(40, 80, 160));
        row = 1;
    }
    struct dirent d;
    for (int i = 0; vfs_readdir(f->path, i, &d) == 1; i++, row++) {
        int ry = y + LIST_TOP + row * ROW_H;
        if (i == f->selected)
            gfx_fill(s, x + 4, ry - 1, w->w - 8, ROW_H, rgb(200, 215, 240));
        gfx_fill(s, x + 10, ry + 3, 10, 10, d.type == DT_DIR ? rgb(230, 180, 60) : rgb(150, 160, 175));
        gfx_text(s, x + 26, ry, d.name, rgb(20, 25, 35));
        if (d.type == DT_FILE) {
            char size[24];
            ksnprintf(size, sizeof size, "%lu B", d.size);
            gfx_text(s, x + w->w - 10 - 8 * (int)strlen(size), ry, size, rgb(110, 115, 125));
        }
    }
    gfx_fill(s, x, y + w->h - 22, w->w, 22, rgb(225, 230, 238));
    gfx_text(s, x + 6, y + w->h - 19, f->info, rgb(60, 70, 90));
}

static void parent(char *path) {
    int n = strlen(path);
    while (n > 1 && path[n - 1] != '/')
        n--;
    path[n > 1 ? n - 1 : 1] = 0;
}

static void files_click(struct window *w, int x, int y) {
    (void)x;
    struct files *f = w->data;
    int row = (y - LIST_TOP) / ROW_H;
    if (y < LIST_TOP || row < 0)
        return;
    if (strcmp(f->path, "/") != 0) {
        if (row == 0) {
            parent(f->path);
            f->selected = -1;
            strcpy(f->info, "");
            return;
        }
        row--;
    }
    struct dirent d;
    if (row >= files_count(f) || vfs_readdir(f->path, row, &d) != 1)
        return;
    if (d.type == DT_DIR) {
        if (strcmp(f->path, "/") != 0)
            strcpy(f->path + strlen(f->path), "/");
        strcpy(f->path + strlen(f->path), d.name);
        f->selected = -1;
        strcpy(f->info, "");
    } else {
        f->selected = row;
        ksnprintf(f->info, sizeof f->info, "%s: %lu bytes", d.name, d.size);
    }
}

struct window *files_create(int x, int y) {
    struct files *f = kzalloc(sizeof *f);
    strcpy(f->path, "/");
    f->selected = -1;
    strcpy(f->info, "Click a folder to open it");
    struct window *w = wm_create("Files", x, y, 300, 260);
    w->data = f;
    w->draw = files_draw;
    w->click = files_click;
    return w;
}

static void sysinfo_draw(struct window *w, struct surface *s, int x, int y) {
    (void)w;
    char line[64];
    uint64_t up = uptime_ms() / 1000;
    uint64_t total = pmm_total_pages() * PAGE_SIZE / (1024 * 1024);
    uint64_t freem = pmm_free_pages() * PAGE_SIZE / (1024 * 1024);
    gfx_text(s, x + 10, y + 8, "x86_64-os", rgb(35, 85, 170));
    ksnprintf(line, sizeof line, "Uptime:  %lu:%02lu:%02lu", up / 3600, up / 60 % 60, up % 60);
    gfx_text(s, x + 10, y + 32, line, rgb(30, 35, 45));
    ksnprintf(line, sizeof line, "Memory:  %lu / %lu MB free", freem, total);
    gfx_text(s, x + 10, y + 52, line, rgb(30, 35, 45));
    ksnprintf(line, sizeof line, "Heap:    %lu KB used", heap_used() / 1024);
    gfx_text(s, x + 10, y + 72, line, rgb(30, 35, 45));
    int bar = (int)((total - freem) * (w->w - 20) / (total ? total : 1));
    gfx_fill(s, x + 10, y + 96, w->w - 20, 10, rgb(210, 215, 225));
    gfx_fill(s, x + 10, y + 96, bar > 2 ? bar : 2, 10, rgb(70, 130, 220));
}

struct window *sysinfo_create(int x, int y) {
    struct window *w = wm_create("System", x, y, 270, 120);
    w->draw = sysinfo_draw;
    return w;
}
