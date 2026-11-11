#include <gui/apps.h>
#include <gui/window_manager.h>
#include <fs/vfs.h>
#include <mm/pmm.h>
#include <mm/heap.h>
#include <drivers/timer.h>
#include <lib/string.h>
#include <kernel/printk.h>
#include <process/process.h>
#include <process/scheduler.h>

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
    gfx_text(s, x + 10, y + 8, "MiniOS", rgb(35, 85, 170));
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

#define TM_ROW 18
#define TM_TOP 26

struct taskmgr {
    int selected_pid;
    char status[64];
};

static const char *state_name(int s) {
    static const char *names[] = { "READY", "RUNNING", "SLEEPING", "BLOCKED", "DONE" };
    return s >= 0 && s < 5 ? names[s] : "?";
}

static void taskmgr_draw(struct window *w, struct surface *s, int x, int y) {
    struct taskmgr *t = w->data;
    struct proc_info list[16];
    int n = process_list(list, 16);
    gfx_fill(s, x, y, w->w, TM_TOP - 4, rgb(225, 230, 238));
    gfx_text(s, x + 8, y + 3, "PID  NAME        STATE     CPU", rgb(30, 40, 60));
    for (int i = 0; i < n; i++) {
        struct proc_info *p = &list[n - 1 - i];
        int ry = y + TM_TOP + i * TM_ROW;
        if (p->pid == t->selected_pid)
            gfx_fill(s, x + 4, ry - 1, w->w - 8, TM_ROW, rgb(200, 215, 240));
        char line[64];
        ksnprintf(line, sizeof line, "%-4d %-11s %-9s %lu ms", p->pid, p->name, state_name(p->state), p->cpu_ms);
        gfx_text(s, x + 8, ry, line, rgb(20, 25, 35));
    }
    struct sched_stats st;
    sched_get_stats(&st);
    char line[80];
    ksnprintf(line, sizeof line, "%d processes, %lu threads, %lu switches", n, st.threads, st.switches);
    gfx_text(s, x + 8, y + w->h - 48, line, rgb(70, 80, 100));
    gfx_fill(s, x + w->w - 100, y + w->h - 26, 92, 20, rgb(220, 70, 60));
    gfx_text(s, x + w->w - 92, y + w->h - 24, "End task", rgb(255, 255, 255));
    gfx_text(s, x + 8, y + w->h - 24, t->status, rgb(70, 80, 100));
}

static void taskmgr_click(struct window *w, int x, int y) {
    struct taskmgr *t = w->data;
    if (x >= w->w - 100 && x < w->w - 8 && y >= w->h - 26 && y < w->h - 6) {
        if (t->selected_pid <= 0) {
            strcpy(t->status, "Select a process first");
        } else if (process_kill(t->selected_pid, UID_ROOT) == 0) {
            ksnprintf(t->status, sizeof t->status, "Ended process %d", t->selected_pid);
            t->selected_pid = 0;
        } else {
            strcpy(t->status, "Process already gone");
        }
        return;
    }
    struct proc_info list[16];
    int n = process_list(list, 16);
    int row = (y - TM_TOP) / TM_ROW;
    if (y >= TM_TOP && row < n)
        t->selected_pid = list[n - 1 - row].pid;
}

struct window *taskmgr_create(int x, int y) {
    struct taskmgr *t = kzalloc(sizeof *t);
    strcpy(t->status, "Click a process to select it");
    struct window *w = wm_create("Task Manager", x, y, 380, 260);
    w->data = t;
    w->draw = taskmgr_draw;
    w->click = taskmgr_click;
    return w;
}

struct calc {
    int64_t acc, cur;
    char op;
    int fresh;
    char display[32];
};

static const char calc_keys[4][4] = {
    { '7', '8', '9', '/' },
    { '4', '5', '6', '*' },
    { '1', '2', '3', '-' },
    { 'C', '0', '=', '+' },
};

static void calc_show(struct calc *c, int64_t v) {
    ksnprintf(c->display, sizeof c->display, "%ld", v);
}

static void calc_apply(struct calc *c) {
    switch (c->op) {
    case '+': c->acc += c->cur; break;
    case '-': c->acc -= c->cur; break;
    case '*': c->acc *= c->cur; break;
    case '/':
        if (c->cur == 0) {
            strcpy(c->display, "Error: divide by 0");
            c->acc = c->cur = 0;
            c->op = 0;
            c->fresh = 1;
            return;
        }
        c->acc /= c->cur;
        break;
    default: c->acc = c->cur; break;
    }
    calc_show(c, c->acc);
}

static void calc_press(struct calc *c, char k) {
    if (k >= '0' && k <= '9') {
        if (c->fresh)
            c->cur = 0;
        c->fresh = 0;
        if (c->cur < 100000000000000L)
            c->cur = c->cur * 10 + (k - '0');
        calc_show(c, c->cur);
    } else if (k == 'C') {
        c->acc = c->cur = 0;
        c->op = 0;
        c->fresh = 0;
        calc_show(c, 0);
    } else if (k == '=') {
        calc_apply(c);
        c->cur = c->acc;
        c->op = 0;
        c->fresh = 1;
    } else {
        if (!c->fresh || !c->op)
            calc_apply(c);
        c->op = k;
        c->cur = 0;
        c->fresh = 1;
    }
}

static void calc_draw(struct window *w, struct surface *s, int x, int y) {
    struct calc *c = w->data;
    gfx_fill(s, x + 8, y + 8, w->w - 16, 32, rgb(225, 235, 225));
    gfx_text(s, x + w->w - 16 - 8 * (int)strlen(c->display), y + 16, c->display, rgb(20, 30, 20));
    for (int r = 0; r < 4; r++)
        for (int col = 0; col < 4; col++) {
            char k = calc_keys[r][col];
            int bx = x + 8 + col * 52, by = y + 50 + r * 40;
            int op = !(k >= '0' && k <= '9');
            gfx_fill(s, bx, by, 46, 34, op ? rgb(70, 130, 220) : rgb(225, 228, 235));
            gfx_char(s, bx + 19, by + 9, k, op ? rgb(255, 255, 255) : rgb(20, 25, 35));
        }
}

static void calc_click(struct window *w, int x, int y) {
    int col = (x - 8) / 52, r = (y - 50) / 40;
    if (x < 8 || y < 50 || col > 3 || r > 3 || (x - 8) % 52 >= 46 || (y - 50) % 40 >= 34)
        return;
    calc_press(w->data, calc_keys[r][col]);
}

static void calc_key(struct window *w, int key) {
    char k = (char)key;
    if (key == '\n')
        k = '=';
    else if (key == '\b' || key == 'c')
        k = 'C';
    if (!((k >= '0' && k <= '9') || k == '+' || k == '-' || k == '*' || k == '/' || k == '=' || k == 'C'))
        return;
    wm_lock();
    calc_press(w->data, k);
    wm_dirty();
    wm_unlock();
}

struct window *calc_create(int x, int y) {
    struct calc *c = kzalloc(sizeof *c);
    strcpy(c->display, "0");
    struct window *w = wm_create("Calculator", x, y, 224, 216);
    w->resizable = 0;
    w->data = c;
    w->draw = calc_draw;
    w->click = calc_click;
    w->key = calc_key;
    return w;
}

#define EDIT_MAX 4096

struct editor {
    char path[64];
    char text[EDIT_MAX];
    int len;
    char status[64];
};

static void editor_load(struct editor *e) {
    struct file *f = vfs_open(e->path, O_READ);
    e->len = 0;
    if (f) {
        int64_t n = vfs_read(f, e->text, EDIT_MAX - 1);
        e->len = n > 0 ? n : 0;
        vfs_close(f);
        ksnprintf(e->status, sizeof e->status, "Opened %s", e->path);
    } else {
        ksnprintf(e->status, sizeof e->status, "New file %s", e->path);
    }
}

static void editor_save(struct editor *e) {
    struct file *f = vfs_open(e->path, O_CREATE | O_TRUNC);
    if (f && vfs_write(f, e->text, e->len) == e->len)
        ksnprintf(e->status, sizeof e->status, "Saved %d bytes to %s", e->len, e->path);
    else
        strcpy(e->status, "Save failed");
    vfs_close(f);
}

static void editor_draw(struct window *w, struct surface *s, int x, int y) {
    struct editor *e = w->data;
    gfx_fill(s, x, y, w->w, 26, rgb(225, 230, 238));
    gfx_fill(s, x + 6, y + 4, 56, 18, rgb(70, 130, 220));
    gfx_text(s, x + 18, y + 5, "Save", rgb(255, 255, 255));
    gfx_fill(s, x + 68, y + 4, 72, 18, rgb(150, 160, 175));
    gfx_text(s, x + 80, y + 5, "Reload", rgb(255, 255, 255));
    gfx_text(s, x + 150, y + 5, e->path, rgb(30, 40, 60));
    int cols = (w->w - 16) / 8, rows = (w->h - 56) / 16;
    int cx = 0, cy = 0;
    for (int i = 0; i <= e->len; i++) {
        if (cy >= rows)
            break;
        if (i == e->len) {
            gfx_fill(s, x + 8 + cx * 8, y + 32 + cy * 16, 2, 16, rgb(35, 85, 170));
            break;
        }
        char ch = e->text[i];
        if (ch == '\n' || cx >= cols) {
            cx = 0;
            cy++;
            if (ch == '\n')
                continue;
        }
        gfx_char(s, x + 8 + cx * 8, y + 32 + cy * 16, ch, rgb(20, 25, 35));
        cx++;
    }
    gfx_fill(s, x, y + w->h - 22, w->w, 22, rgb(225, 230, 238));
    gfx_text(s, x + 6, y + w->h - 19, e->status, rgb(60, 70, 90));
}

static void editor_click(struct window *w, int x, int y) {
    struct editor *e = w->data;
    if (y < 4 || y >= 22)
        return;
    if (x >= 6 && x < 62)
        editor_save(e);
    else if (x >= 68 && x < 140)
        editor_load(e);
}

static void editor_key(struct window *w, int key) {
    struct editor *e = w->data;
    wm_lock();
    if (key == '\b') {
        if (e->len > 0)
            e->len--;
    } else if ((key == '\n' || key == '\t' || (key >= ' ' && key <= '~')) && e->len < EDIT_MAX - 1) {
        e->text[e->len++] = (char)key;
    }
    strcpy(e->status, "Modified - click Save");
    wm_dirty();
    wm_unlock();
}

struct window *editor_create(int x, int y, const char *path) {
    struct editor *e = kzalloc(sizeof *e);
    strncpy(e->path, path, sizeof e->path - 1);
    struct window *w = wm_create("Text Editor", x, y, 460, 300);
    w->data = e;
    w->draw = editor_draw;
    w->click = editor_click;
    w->key = editor_key;
    editor_load(e);
    return w;
}
