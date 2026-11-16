#include <gui/apps.h>
#include <gui/image.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/session.h>
#include <gui/notification.h>
#include <fs/vfs.h>
#include <process/process.h>
#include <mm/heap.h>
#include <drivers/serial.h>
#include <lib/printf.h>
#include <lib/string.h>

#define BAR_H    44
#define SIDE_W   150
#define STATUS_H 26
#define CELL_W   92
#define CELL_H   86
#define HISTORY  8

struct files {
    char path[PATH_MAX];
    char back[HISTORY][PATH_MAX];
    int back_count;
    int selected;
    int scroll;
    int confirm_delete;
    char clip[PATH_MAX];
    char info[96];
};

struct place {
    const char *label;
    const char *sub;
    uint32_t dot;
};

static const struct place places[] = {
    { "Home", "", 0x5AA6FF }, { "Desktop", "/Desktop", 0x7C8CFF }, { "Documents", "/Documents", 0x4FC98A },
    { "Downloads", "/Downloads", 0x5AB4F0 }, { "Music", "/Music", 0xE070C0 }, { "Pictures", "/Pictures", 0xF0B43C },
    { "Videos", "/Videos", 0xE6505A },
};
#define PLACES (int)(sizeof places / sizeof *places)

static const struct place devices[] = {
    { "System", "/", 0x8C98BE }, { "Disk", "/disk", 0x4FC98A }, { "Temporary", "/tmp", 0x5AB4F0 },
};
#define DEVICES (int)(sizeof devices / sizeof *devices)

static const char *const actions[] = { "New Folder", "Copy", "Paste", "Delete" };
static const int action_w[] = { 92, 52, 56, 64 };

static void place_path(int i, char *out) {
    if (i < PLACES)
        ksnprintf(out, PATH_MAX, "%s%s", session_home(), places[i].sub);
    else
        strcpy(out, devices[i - PLACES].sub);
}

static int count_items(const char *path) {
    struct dirent d;
    int n = 0;
    while (vfs_readdir(path, n, &d) == 1)
        n++;
    return n;
}

static int columns(struct window *w) {
    int c = (w->w - SIDE_W - 16) / CELL_W;
    return c > 0 ? c : 1;
}

static int visible_rows(struct window *w) {
    int r = (w->h - BAR_H - STATUS_H - 8) / CELL_H;
    return r > 0 ? r : 1;
}

static int actions_x(struct window *w) {
    int total = 0;
    for (int i = 0; i < 4; i++)
        total += action_w[i] + 6;
    return w->w - total - 6;
}

static void files_draw(struct window *w, struct surface *s, int x, int y) {
    struct files *f = w->data;
    if (!f->path[0])
        strcpy(f->path, session_home());
    ui_background(s, x, y, w->w, w->h);
    gfx_fill(s, x, y, w->w, BAR_H, UI_SIDE);
    gfx_fill(s, x, y + BAR_H - 1, w->w, 1, UI_LINE);
    ui_button(s, x + 8, y + 8, 28, 28, "<", 0);
    ui_button(s, x + 40, y + 8, 28, 28, "^", 0);
    int ax = actions_x(w);
    gfx_round(s, x + 76, y + 8, ax - 84, 28, 8, UI_BG, 255);
    gfx_round_frame(s, x + 76, y + 8, ax - 84, 28, 8, UI_LINE, 255);
    ui_text_fit(s, x + 86, y + 14, ax - 104, f->path, UI_TEXT);
    for (int i = 0, bx = ax; i < 4; bx += action_w[i] + 6, i++)
        ui_button(s, x + bx, y + 8, action_w[i], 28, actions[i], i == 3 && f->confirm_delete);

    ui_sidebar(s, x, y + BAR_H, SIDE_W, w->h - BAR_H);
    int sy = y + BAR_H + 10;
    char path[PATH_MAX];
    for (int i = 0; i < PLACES + DEVICES; i++) {
        if (i == PLACES) {
            gfx_text(s, x + 14, sy + 6, "Devices", UI_DIM);
            sy += 28;
        }
        place_path(i, path);
        const struct place *p = i < PLACES ? &places[i] : &devices[i - PLACES];
        ui_side_item(s, x, sy, SIDE_W, p->label, p->dot, strcmp(path, f->path) == 0);
        sy += 28;
    }

    int cols = columns(w), gx = x + SIDE_W + 8, gy = y + BAR_H + 8;
    struct dirent d;
    int shown = cols * visible_rows(w);
    for (int i = 0; i < shown && vfs_readdir(f->path, f->scroll * cols + i, &d) == 1; i++) {
        int idx = f->scroll * cols + i;
        int cx = gx + (i % cols) * CELL_W, cy = gy + (i / cols) * CELL_H;
        if (idx == f->selected)
            gfx_round(s, cx + 2, cy, CELL_W - 4, CELL_H - 4, 10, ui_accent(), 110);
        if (d.type == DT_DIR)
            ui_folder(s, cx + (CELL_W - 48) / 2, cy + 6, 48);
        else
            ui_file(s, cx + (CELL_W - 44) / 2, cy + 6, 44);
        int tw = gfx_text_width(d.name);
        if (tw > CELL_W - 6)
            tw = CELL_W - 6;
        ui_text_fit(s, cx + (CELL_W - tw) / 2, cy + 60, CELL_W - 6, d.name, UI_TEXT);
    }
    int total = count_items(f->path);
    gfx_fill(s, x + SIDE_W, y + w->h - STATUS_H, w->w - SIDE_W, STATUS_H, UI_SIDE);
    char status[128];
    if (f->info[0])
        ksnprintf(status, sizeof status, "%d items  -  %s", total, f->info);
    else
        ksnprintf(status, sizeof status, "%d items", total);
    ui_text_fit(s, x + SIDE_W + 10, y + w->h - STATUS_H + 5, w->w - SIDE_W - 20, status, UI_DIM);
}

static void join(const char *dir, const char *name, char *out) {
    ksnprintf(out, PATH_MAX, "%s%s%s", dir, strcmp(dir, "/") ? "/" : "", name);
}

static void open_dir(struct files *f, const char *path, int remember) {
    if (strcmp(path, f->path) == 0)
        return;
    struct dirent st;
    if (vfs_stat(path, &st) || st.type != DT_DIR) {
        ksnprintf(f->info, sizeof f->info, "%s is not available", path);
        return;
    }
    if (vfs_access(path, session_uid(), 5)) {
        ksnprintf(f->info, sizeof f->info, "permission denied: %s", path);
        return;
    }
    if (remember) {
        if (f->back_count == HISTORY) {
            memmove(f->back[0], f->back[1], (HISTORY - 1) * PATH_MAX);
            f->back_count--;
        }
        strcpy(f->back[f->back_count++], f->path);
    }
    strcpy(f->path, path);
    f->selected = -1;
    f->scroll = 0;
    f->confirm_delete = 0;
    f->info[0] = 0;
    char line[PATH_MAX + 16];
    ksnprintf(line, sizeof line, "files: open %s\n", path);
    serial_write(line);
}

static void go_up(struct files *f) {
    char parent[PATH_MAX];
    strcpy(parent, f->path);
    int n = (int)strlen(parent);
    while (n > 1 && parent[n - 1] != '/')
        n--;
    parent[n > 1 ? n - 1 : 1] = 0;
    open_dir(f, parent, 1);
}

static int copy_file(const char *from, const char *to) {
    uint32_t uid = session_uid();
    struct file *in, *out;
    if (vfs_open_as(from, O_READ, uid, &in))
        return -1;
    if (vfs_open_as(to, O_CREATE | O_TRUNC | O_WRITE, uid, &out)) {
        vfs_close(in);
        return -1;
    }
    char buf[512];
    int64_t n;
    int r = 0;
    while ((n = vfs_read(in, buf, sizeof buf)) > 0)
        if (vfs_write(out, buf, n) != n) {
            r = -1;
            break;
        }
    vfs_close(in);
    vfs_close(out);
    return n < 0 ? -1 : r;
}

static const char *base_name(const char *path) {
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '/')
            b = p + 1;
    return b;
}

static void run_action(struct files *f, int a) {
    struct dirent d;
    char full[PATH_MAX];
    int have = f->selected >= 0 && vfs_readdir(f->path, f->selected, &d) == 1;
    if (have)
        join(f->path, d.name, full);
    if (a != 3)
        f->confirm_delete = 0;
    if (a == 0) {
        char name[32];
        for (int i = 1; i < 100; i++) {
            ksnprintf(name, sizeof name, i == 1 ? "New Folder" : "New Folder %d", i);
            join(f->path, name, full);
            struct dirent st;
            if (vfs_stat(full, &st) == 0)
                continue;
            int r = vfs_mkdir(full, session_uid());
            ksnprintf(f->info, sizeof f->info, r ? "cannot create a folder here" : "created %s", name);
            break;
        }
    } else if (a == 1) {
        if (have && d.type == DT_FILE) {
            strcpy(f->clip, full);
            ksnprintf(f->info, sizeof f->info, "copied %s", d.name);
        } else {
            strcpy(f->info, "select a file to copy");
        }
    } else if (a == 2) {
        if (!f->clip[0]) {
            strcpy(f->info, "nothing to paste");
            return;
        }
        char target[PATH_MAX];
        join(f->path, base_name(f->clip), target);
        struct dirent st;
        if (vfs_stat(target, &st) == 0) {
            char name[64];
            ksnprintf(name, sizeof name, "copy of %s", base_name(f->clip));
            join(f->path, name, target);
        }
        int r = copy_file(f->clip, target);
        ksnprintf(f->info, sizeof f->info, r ? "cannot paste here" : "pasted %s", base_name(target));
    } else if (a == 3) {
        if (!have) {
            strcpy(f->info, "select something to delete");
        } else if (!f->confirm_delete) {
            f->confirm_delete = 1;
            ksnprintf(f->info, sizeof f->info, "click Delete again to delete %s", d.name);
        } else {
            int r = vfs_unlink(full, session_uid());
            f->confirm_delete = 0;
            f->selected = -1;
            ksnprintf(f->info, sizeof f->info, r == 0 ? "deleted %s" : r == -ENOTEMPTY ? "%s is not empty"
                      : "cannot delete %s", d.name);
        }
    }
}

static void files_click(struct window *w, int x, int y) {
    struct files *f = w->data;
    if (y < BAR_H) {
        if (ui_hit(x, y, 8, 8, 28, 28) && f->back_count > 0) {
            char prev[PATH_MAX];
            strcpy(prev, f->back[--f->back_count]);
            open_dir(f, prev, 0);
        } else if (ui_hit(x, y, 40, 8, 28, 28)) {
            go_up(f);
        }
        for (int i = 0, bx = actions_x(w); i < 4; bx += action_w[i] + 6, i++)
            if (ui_hit(x, y, bx, 8, action_w[i], 28))
                run_action(f, i);
        return;
    }
    if (x < SIDE_W) {
        int sy = BAR_H + 10;
        char path[PATH_MAX];
        for (int i = 0; i < PLACES + DEVICES; i++) {
            if (i == PLACES)
                sy += 28;
            if (ui_hit(x, y, 0, sy, SIDE_W, 26)) {
                place_path(i, path);
                open_dir(f, path, 1);
            }
            sy += 28;
        }
        return;
    }
    int cols = columns(w), col = (x - SIDE_W - 8) / CELL_W, row = (y - BAR_H - 8) / CELL_H;
    if (x < SIDE_W + 8 || col >= cols || y < BAR_H + 8 || row >= visible_rows(w))
        return;
    int idx = f->scroll * cols + row * cols + col;
    struct dirent d;
    if (vfs_readdir(f->path, idx, &d) != 1) {
        f->selected = -1;
        f->confirm_delete = 0;
        f->info[0] = 0;
        return;
    }
    char full[PATH_MAX];
    join(f->path, d.name, full);
    if (f->selected == idx) {
        if (d.type == DT_DIR) {
            open_dir(f, full, 1);
        } else if (d.type == DT_FILE && image_is_supported(d.name)) {
            viewer_open(full);
        } else if (d.type == DT_FILE && strlen(d.name) > 4 && strcmp(d.name + strlen(d.name) - 4, ".tar") == 0) {
            archive_open(full);
        } else if (d.type == DT_FILE) {
            const char *argv[] = { "editor", full };
            if (process_spawn_as("/bin/editor", 2, argv, (int)session_uid(), session_home()) < 0)
                notify("Could not open %s", d.name);
        }
        return;
    }
    f->selected = idx;
    f->confirm_delete = 0;
    if (d.type == DT_DIR)
        ksnprintf(f->info, sizeof f->info, "%s: folder (click again to open)", d.name);
    else
        ksnprintf(f->info, sizeof f->info, "%s: %lu bytes (click again to open)", d.name, d.size);
}

static void files_key(struct window *w, int key) {
    struct files *f = w->data;
    int cols = columns(w), total = count_items(f->path);
    if (key == 0x101 && (f->scroll + visible_rows(w)) * cols < total)
        f->scroll++;
    else if (key == 0x100 && f->scroll > 0)
        f->scroll--;
    else if (key == '\b')
        go_up(f);
    wm_dirty();
}

struct window *files_create(int x, int y) {
    struct files *f = kzalloc(sizeof *f);
    f->selected = -1;
    struct window *w = wm_create("Files", x, y, 660, 400);
    w->data = f;
    w->draw = files_draw;
    w->click = files_click;
    w->key = files_key;
    w->min_w = 480;
    w->min_h = 300;
    return w;
}
