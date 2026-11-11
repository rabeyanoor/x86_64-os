#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/widgets.h>
#include <gui/notification.h>
#include <fs/vfs.h>
#include <process/process.h>
#include <mm/heap.h>
#include <lib/printf.h>
#include <lib/string.h>

#define ROW_H 18
#define LIST_TOP 28

struct files {
    char path[PATH_MAX];
    int selected;
    char info[80];
};

static void files_draw(struct window *w, struct surface *s, int x, int y) {
    struct files *f = w->data;
    gfx_fill(s, x, y, w->w, LIST_TOP - 4, rgb(225, 230, 238));
    widget_button(s, x + 4, y + 2, 28, 20, "..", rgb(240, 242, 246), 0);
    gfx_text(s, x + 40, y + 4, f->path, rgb(30, 40, 60));
    struct dirent d;
    for (int i = 0; vfs_readdir(f->path, i, &d) == 1; i++) {
        int ry = y + LIST_TOP + i * ROW_H;
        if (i == f->selected)
            gfx_fill(s, x + 4, ry - 1, w->w - 8, ROW_H, rgb(200, 215, 240));
        gfx_fill(s, x + 10, ry + 3, 10, 10, d.type == DT_DIR ? rgb(230, 180, 60) : d.type == DT_DEV ? rgb(140, 100, 200) : rgb(150, 160, 175));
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

static void go_up(char *path) {
    int n = (int)strlen(path);
    while (n > 1 && path[n - 1] != '/')
        n--;
    path[n > 1 ? n - 1 : 1] = 0;
}

static void files_click(struct window *w, int x, int y) {
    struct files *f = w->data;
    if (widget_inside(x, y, 4, 2, 28, 20)) {
        go_up(f->path);
        f->selected = -1;
        f->info[0] = 0;
        return;
    }
    int row = (y - LIST_TOP) / ROW_H;
    struct dirent d;
    if (y < LIST_TOP || vfs_readdir(f->path, row, &d) != 1)
        return;
    char full[PATH_MAX];
    ksnprintf(full, sizeof full, "%s%s%s", f->path, strcmp(f->path, "/") ? "/" : "", d.name);
    if (d.type == DT_DIR) {
        strcpy(f->path, full);
        f->selected = -1;
        f->info[0] = 0;
    } else if (f->selected == row && d.type == DT_FILE) {
        const char *argv[] = { "editor", full };
        if (process_spawn_as("/bin/editor", 2, argv, UID_USER, "/home/user") < 0)
            notify("Could not open %s", d.name);
    } else {
        f->selected = row;
        ksnprintf(f->info, sizeof f->info, "%s: %lu bytes, mode %o (click again to open)", d.name, d.size, d.mode);
    }
}

struct window *files_create(int x, int y) {
    struct files *f = kzalloc(sizeof *f);
    strcpy(f->path, "/home/user");
    f->selected = -1;
    strcpy(f->info, "Click a folder to open it");
    struct window *w = wm_create("Files", x, y, 340, 300);
    w->data = f;
    w->draw = files_draw;
    w->click = files_click;
    return w;
}
