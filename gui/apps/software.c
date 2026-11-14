#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/session.h>
#include <gui/notification.h>
#include <gui/taskbar.h>
#include <fs/vfs.h>
#include <process/process.h>
#include <mm/heap.h>
#include <drivers/serial.h>
#include <lib/printf.h>
#include <lib/string.h>

#define REPO      "/var/pkg"
#define DB        "/usr/local/share/pkg"
#define MAX_PKGS  24
#define SIDE_W    160
#define CARD_H    64

struct package {
    char name[32];
    char version[16];
    char description[96];
    char installed[16];
};

static struct package pkgs[MAX_PKGS];
static int pkg_count;
static int busy_pid;
static char busy_name[32];
static int busy_remove;
static int view;
static char search[24];
static int search_len;
static char last_check[32];
static int check_count;

static const char *const views[] = { "All Apps", "Installed", "Updates" };

static uint64_t octal(const char *s, int len) {
    uint64_t v = 0;
    for (int i = 0; i < len && s[i] >= '0' && s[i] <= '7'; i++)
        v = v * 8 + (uint64_t)(s[i] - '0');
    return v;
}

static void field(const char *text, uint64_t len, const char *key, char *out, int size) {
    uint64_t k = strlen(key);
    for (uint64_t i = 0; i + k < len; i++) {
        if ((i == 0 || text[i - 1] == '\n') && strncmp(text + i, key, k) == 0 && text[i + k] == '=') {
            int n = 0;
            for (uint64_t j = i + k + 1; j < len && text[j] != '\n' && n < size - 1; j++)
                out[n++] = text[j];
            out[n] = 0;
            return;
        }
    }
}

static int read_manifest(const char *path, struct package *p) {
    struct dirent st;
    if (vfs_stat(path, &st) || st.type != DT_FILE || st.size > 4 * 1024 * 1024)
        return -1;
    uint8_t *data = kmalloc(st.size + 1);
    struct file *f = data ? vfs_open(path, O_READ) : 0;
    if (!f) {
        kfree(data);
        return -1;
    }
    uint64_t got = 0;
    int64_t n;
    while (got < st.size && (n = vfs_read(f, data + got, st.size - got)) > 0)
        got += (uint64_t)n;
    vfs_close(f);
    int found = -1;
    for (uint64_t off = 0; off + 512 <= got && data[off]; ) {
        const char *h = (const char *)data + off;
        uint64_t size = octal(h + 124, 12);
        const char *name = h;
        while (name[0] == '.' && name[1] == '/')
            name += 2;
        if (strcmp(name, "MANIFEST") == 0 && off + 512 + size <= got) {
            const char *text = (const char *)data + off + 512;
            memset(p, 0, sizeof *p);
            field(text, size, "name", p->name, sizeof p->name);
            field(text, size, "version", p->version, sizeof p->version);
            field(text, size, "description", p->description, sizeof p->description);
            found = p->name[0] ? 0 : -1;
            break;
        }
        off += 512 + (size + 511) / 512 * 512;
    }
    kfree(data);
    return found;
}

static void installed_version(struct package *p) {
    char path[96];
    ksnprintf(path, sizeof path, "%s/%s.list", DB, p->name);
    p->installed[0] = 0;
    struct file *f = vfs_open(path, O_READ);
    if (!f)
        return;
    char buf[32];
    int64_t n = vfs_read(f, buf, sizeof buf - 1);
    vfs_close(f);
    buf[n > 0 ? n : 0] = 0;
    int i = 0;
    while (buf[i] && buf[i] != '\n' && i < (int)sizeof p->installed - 1) {
        p->installed[i] = buf[i];
        i++;
    }
    p->installed[i] = 0;
    if (!p->installed[0])
        strcpy(p->installed, "?");
}

static void refresh(void) {
    pkg_count = 0;
    struct dirent d;
    char path[96];
    for (int i = 0; vfs_readdir(REPO, i, &d) == 1 && pkg_count < MAX_PKGS; i++) {
        ksnprintf(path, sizeof path, "%s/%s", REPO, d.name);
        if (read_manifest(path, &pkgs[pkg_count]) == 0) {
            installed_version(&pkgs[pkg_count]);
            pkg_count++;
        }
    }
}

static int busy(void) {
    if (!busy_pid)
        return 0;
    struct process *p = process_find(busy_pid);
    if (p && !p->exited)
        return 1;
    busy_pid = 0;
    refresh();
    for (int i = 0; i < pkg_count; i++)
        if (strcmp(pkgs[i].name, busy_name) == 0) {
            int ok = busy_remove ? !pkgs[i].installed[0] : pkgs[i].installed[0] != 0;
            notify(ok ? (busy_remove ? "Removed %s" : "Installed %s") : "Could not change %s", busy_name);
        }
    return 0;
}

static void run_pkg(const char *verb, const char *name) {
    const char *argv[] = { "pkg", verb, name };
    int pid = process_spawn_as("/bin/pkg", 3, argv, (int)session_uid(), session_home());
    if (pid < 0) {
        notify("Could not start pkg");
        return;
    }
    busy_pid = pid;
    busy_remove = verb[0] == 'r';
    strncpy(busy_name, name, sizeof busy_name - 1);
    char line[80];
    ksnprintf(line, sizeof line, "software: %s %s\n", verb, name);
    serial_write(line);
}

static int has_update(const struct package *p) {
    return p->installed[0] && strcmp(p->installed, p->version) != 0;
}

static int matches(const struct package *p) {
    if (view == 1 && !p->installed[0])
        return 0;
    if (view == 2 && !has_update(p))
        return 0;
    if (!search_len)
        return 1;
    for (const char *h = p->name; *h; h++) {
        int k = 0;
        while (k < search_len && h[k] && (h[k] | 32) == (search[k] | 32))
            k++;
        if (k == search_len)
            return 1;
    }
    return 0;
}

static void app_icon(struct surface *s, int x, int y, const char *name) {
    uint32_t colors[] = { 0x3B82F6, 0xA06EE6, 0x4FC98A, 0xF0B43C, 0xE6505A, 0x5AB4F0 };
    uint32_t c = colors[(unsigned char)name[0] % 6];
    gfx_round(s, x, y, 40, 40, 10, c, 255);
    char letter[2] = { (char)(name[0] >= 'a' && name[0] <= 'z' ? name[0] - 32 : name[0]), 0 };
    gfx_text(s, x + 16, y + 12, letter, 0xFFFFFF);
}

static void software_draw(struct window *w, struct surface *s, int x, int y) {
    int working = busy();
    ui_background(s, x, y, w->w, w->h);
    ui_sidebar(s, x, y, SIDE_W, w->h);
    gfx_text(s, x + 16, y + 14, "Software", UI_TEXT);
    for (int i = 0; i < 3; i++)
        ui_side_item(s, x, y + 44 + i * 32, SIDE_W, views[i], i == 2 ? UI_WARN : i == 1 ? UI_GOOD : 0x5AA6FF, i == view);
    int px = x + SIDE_W + 16, pw = w->w - SIDE_W - 32;
    gfx_round(s, px, y + 12, pw, 32, 10, UI_SIDE, 255);
    gfx_round_frame(s, px, y + 12, pw, 32, 10, UI_LINE, 255);
    gfx_circle(s, px + 18, y + 27, 6, UI_DIM);
    gfx_circle(s, px + 18, y + 27, 4, UI_SIDE);
    if (search_len)
        gfx_text(s, px + 34, y + 20, search, UI_TEXT);
    else
        gfx_text(s, px + 34, y + 20, "Search apps (type to filter)", UI_DIM);
    int cy = y + 58, shown = 0;
    for (int i = 0; i < pkg_count && cy + CARD_H < y + w->h - 8; i++) {
        struct package *p = &pkgs[i];
        if (!matches(p))
            continue;
        ui_card(s, px, cy, pw, CARD_H);
        app_icon(s, px + 12, cy + 12, p->name);
        ui_title(s, px + 64, cy + 12, p->name);
        char ver[48];
        ksnprintf(ver, sizeof ver, p->installed[0] ? "%s (installed %s)" : "%s", p->version, p->installed);
        gfx_text(s, px + 64 + gfx_text_width(p->name) + 16, cy + 12, ver, UI_DIM);
        ui_text_fit(s, px + 64, cy + 34, pw - 200, p->description, UI_DIM);
        const char *label = has_update(p) ? "Update" : p->installed[0] ? "Remove" : "Install";
        if (working && strcmp(busy_name, p->name) == 0)
            label = busy_remove ? "Removing" : "Installing";
        ui_button(s, px + pw - 110, cy + 16, 96, 30, label, !p->installed[0] || has_update(p));
        cy += CARD_H + 8;
        shown++;
    }
    if (!shown)
        gfx_text(s, px, cy + 10, view == 2 ? "Everything is up to date." : "No packages found.", UI_DIM);
}

static void software_click(struct window *w, int x, int y) {
    if (x < SIDE_W) {
        for (int i = 0; i < 3; i++)
            if (ui_hit(x, y, 0, 44 + i * 32, SIDE_W, 30))
                view = i;
        refresh();
        return;
    }
    int px = SIDE_W + 16, pw = w->w - SIDE_W - 32, cy = 58;
    for (int i = 0; i < pkg_count && cy + CARD_H < w->h - 8; i++) {
        struct package *p = &pkgs[i];
        if (!matches(p))
            continue;
        if (ui_hit(x, y, px + pw - 110, cy + 16, 96, 30) && !busy())
            run_pkg(p->installed[0] && !has_update(p) ? "remove" : "install", p->name);
        cy += CARD_H + 8;
    }
}

static void software_key(struct window *w, int key) {
    (void)w;
    if (key == '\b' && search_len > 0)
        search[--search_len] = 0;
    else if (key >= 32 && key < 127 && search_len < (int)sizeof search - 1) {
        search[search_len++] = (char)key;
        search[search_len] = 0;
    }
    wm_dirty();
}

struct window *software_create(int x, int y) {
    refresh();
    struct window *w = wm_create("Software", x, y, 640, 400);
    w->draw = software_draw;
    w->click = software_click;
    w->key = software_key;
    w->min_w = 520;
    w->min_h = 300;
    return w;
}

static void check_updates(void) {
    refresh();
    check_count = 0;
    for (int i = 0; i < pkg_count; i++)
        if (has_update(&pkgs[i]))
            check_count++;
    struct rtc_time t;
    int wd;
    clock_local(&t, &wd);
    ksnprintf(last_check, sizeof last_check, "%04d-%02d-%02d %02d:%02d", t.year, t.month, t.day, t.hour, t.minute);
    char line[64];
    ksnprintf(line, sizeof line, "updates: %d available\n", check_count);
    serial_write(line);
}

static void refresh_icon(struct surface *s, int cx, int cy, uint32_t c) {
    ui_arc(s, cx, cy, 34, 7, 30, 170, c);
    ui_arc(s, cx, cy, 34, 7, 210, 350, c);
    ui_triangle(s, cx - 8, cy + 31, cx + 6, cy + 20, cx + 6, cy + 42, c);
    ui_triangle(s, cx + 8, cy - 31, cx - 6, cy - 42, cx - 6, cy - 20, c);
}

static void updates_draw(struct window *w, struct surface *s, int x, int y) {
    busy();
    ui_background(s, x, y, w->w, w->h);
    refresh_icon(s, x + 90, y + 100, ui_accent());
    ui_title(s, x + 170, y + 50, "System Update");
    char line[96];
    if (!last_check[0]) {
        gfx_text(s, x + 170, y + 80, "Not checked yet.", UI_DIM);
    } else if (check_count == 0) {
        gfx_text(s, x + 170, y + 80, "Your system is up to date!", UI_GOOD);
    } else {
        ksnprintf(line, sizeof line, "%d package update%s available.", check_count, check_count == 1 ? "" : "s");
        gfx_text(s, x + 170, y + 80, line, UI_WARN);
    }
    if (last_check[0]) {
        ksnprintf(line, sizeof line, "Last checked: %s", last_check);
        gfx_text(s, x + 170, y + 104, line, UI_DIM);
    }
    ui_button(s, x + 170, y + 134, 170, 32, "Check for Updates", 1);
    if (check_count)
        ui_button(s, x + 350, y + 134, 120, 32, "Install All", 0);
    gfx_fill(s, x + 20, y + 196, w->w - 40, 1, UI_LINE);
    gfx_text(s, x + 20, y + 210, "Packages are compared with the repository in /var/pkg.", UI_DIM);
    gfx_text(s, x + 20, y + 230, "Kernel updates come with a new ISO image.", UI_DIM);
}

static void updates_click(struct window *w, int x, int y) {
    (void)w;
    if (ui_hit(x, y, 170, 134, 170, 32))
        check_updates();
    if (check_count && ui_hit(x, y, 350, 134, 120, 32) && !busy())
        for (int i = 0; i < pkg_count; i++)
            if (has_update(&pkgs[i])) {
                run_pkg("install", pkgs[i].name);
                break;
            }
}

struct window *updates_create(int x, int y) {
    struct window *w = wm_create("Updates", x, y, 520, 270);
    w->draw = updates_draw;
    w->click = updates_click;
    w->resizable = 0;
    return w;
}
