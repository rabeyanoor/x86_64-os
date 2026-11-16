#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/session.h>
#include <gui/notification.h>
#include <gui/taskbar.h>
#include <gui/settings.h>
#include <fs/vfs.h>
#include <process/process.h>
#include <mm/heap.h>
#include <drivers/serial.h>
#include <lib/printf.h>
#include <lib/string.h>

#define REPO      "/var/pkg"
#define DB        "/usr/local/share/pkg"
#define MAX_PKGS  24
#define SIDE_W    170
#define TOP_H     56
#define CARD_H    84
#define FEATURE_H 116
#define MAX_CATS  8

struct package {
    char name[32];
    char version[16];
    char description[96];
    char category[24];
    char installed[16];
};

static struct package pkgs[MAX_PKGS];
static int pkg_count;
static int busy_pid;
static char busy_name[32];
static int busy_remove;
static int tab;
static int category = -1;
static char cats[MAX_CATS][24];
static int cat_count;
static char search[24];
static int search_len;
static char last_check[32];
static int check_count;

enum { TAB_DISCOVER, TAB_INSTALLED, TAB_UPDATES, TABS };
static const char *const tabs[TABS] = { "Discover", "Installed", "Updates" };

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
            field(text, size, "category", p->category, sizeof p->category);
            if (!p->category[0])
                strcpy(p->category, "Utilities");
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

static void add_category(const char *c) {
    for (int i = 0; i < cat_count; i++)
        if (strcmp(cats[i], c) == 0)
            return;
    if (cat_count < MAX_CATS)
        strcpy(cats[cat_count++], c);
}

static void refresh(void) {
    pkg_count = 0;
    cat_count = 0;
    struct dirent d;
    char path[96];
    for (int i = 0; vfs_readdir(REPO, i, &d) == 1 && pkg_count < MAX_PKGS; i++) {
        uint64_t len = strlen(d.name);
        if (len < 5 || strcmp(d.name + len - 4, ".pkg") != 0)
            continue;
        ksnprintf(path, sizeof path, "%s/%s", REPO, d.name);
        if (read_manifest(path, &pkgs[pkg_count]) == 0) {
            installed_version(&pkgs[pkg_count]);
            add_category(pkgs[pkg_count].category);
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
    const char *argv[] = { "xpm", verb, name };
    int pid = process_spawn_as("/bin/xpm", 3, argv, (int)session_uid(), session_home());
    if (pid < 0) {
        notify("Could not start xpm");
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

static int lower(int c) {
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int contains(const char *hay, const char *needle, int n) {
    for (; *hay; hay++) {
        int k = 0;
        while (k < n && hay[k] && lower(hay[k]) == lower(needle[k]))
            k++;
        if (k == n)
            return 1;
    }
    return n == 0;
}

static int matches(const struct package *p) {
    if (tab == TAB_INSTALLED && !p->installed[0])
        return 0;
    if (tab == TAB_UPDATES && !has_update(p))
        return 0;
    if (category >= 0 && strcmp(p->category, cats[category]) != 0)
        return 0;
    return contains(p->name, search, search_len) || contains(p->description, search, search_len);
}

static int featured(void) {
    if (tab != TAB_DISCOVER || search_len || category >= 0)
        return -1;
    for (int i = 0; i < pkg_count; i++)
        if (!pkgs[i].installed[0])
            return i;
    return pkg_count ? 0 : -1;
}

static int list_y(void) {
    return TOP_H + (featured() >= 0 ? FEATURE_H + 34 : 4);
}

static int card_rect(struct window *w, int k, int *x, int *y, int *cw) {
    int pw = w->w - SIDE_W - 32;
    if (tab == TAB_DISCOVER) {
        *cw = (pw - 12) / 2;
        *x = SIDE_W + 16 + (k % 2) * (*cw + 12);
        *y = list_y() + (k / 2) * (CARD_H + 10);
    } else {
        *cw = pw;
        *x = SIDE_W + 16;
        *y = list_y() + k * (CARD_H + 10);
    }
    return *y + CARD_H <= w->h - 8;
}

static void app_icon(struct surface *s, int x, int y, int size, const char *name) {
    static const uint32_t colors[] = { 0x3B82F6, 0xA06EE6, 0x4FC98A, 0xF0B43C, 0xE6505A, 0x5AB4F0 };
    uint32_t c = colors[(unsigned char)name[0] % 6];
    gfx_round(s, x, y, size, size, size / 4, c, 255);
    gfx_blend(s, x + 3, y + 2, size - 6, size / 3, 0xFFFFFF, 40);
    char letter[2] = { (char)(name[0] >= 'a' && name[0] <= 'z' ? name[0] - 32 : name[0]), 0 };
    if (size >= 56)
        gfx_text_big(s, x + (size - gfx_text_big_width(letter, 2)) / 2, y + size / 2 - 16, letter, 0xFFFFFF, 2);
    else
        gfx_text_bold(s, x + (size - gfx_text_bold_width(letter)) / 2, y + size / 2 - 9, letter, 0xFFFFFF);
}

static const char *action(const struct package *p, int working) {
    if (working && strcmp(busy_name, p->name) == 0)
        return busy_remove ? "Removing" : "Installing";
    return has_update(p) ? "Update" : p->installed[0] ? "Remove" : "Install";
}

#define BTN_W 86
#define BTN_H 26

static void card(struct surface *s, int x, int y, int cw, const struct package *p, int working) {
    ui_card(s, x, y, cw, CARD_H);
    app_icon(s, x + 12, y + 18, 44, p->name);
    ui_title(s, x + 68, y + 10, p->name);
    char ver[48];
    ksnprintf(ver, sizeof ver, p->installed[0] ? "%s, installed %s" : "%s", p->version, p->installed);
    ui_text_fit(s, x + 68 + gfx_text_width(p->name) + 10, y + 10, cw - 92 - BTN_W - gfx_text_width(p->name), ver,
                UI_DIM);
    ui_text_wrap(s, x + 68, y + 34, cw - 80, p->description, UI_DIM, 2);
    ui_button(s, x + cw - BTN_W - 10, y + 8, BTN_W, BTN_H, action(p, working), !p->installed[0] || has_update(p));
}

static void software_draw(struct window *w, struct surface *s, int x, int y) {
    int working = busy();
    ui_background(s, x, y, w->w, w->h);
    ui_sidebar(s, x, y, SIDE_W, w->h);
    gfx_text(s, x + 16, y + 14, "Software", UI_TEXT);
    gfx_text(s, x + 16, y + 46, "Categories", UI_DIM);
    ui_side_item(s, x, y + 68, SIDE_W, "All Apps", 0x5AA6FF, category < 0);
    static const uint32_t dots[] = { 0x4FC98A, 0xA06EE6, 0xF0B43C, 0xE6505A, 0x5AB4F0, 0xE070C0, 0x46C8DC, 0x8C98BE };
    for (int i = 0; i < cat_count; i++)
        ui_side_item(s, x, y + 100 + i * 32, SIDE_W, cats[i], dots[i % 8], category == i);
    int px = x + SIDE_W + 16, pw = w->w - SIDE_W - 32;
    for (int i = 0; i < TABS; i++) {
        int tx = px + i * 104;
        gfx_round(s, tx, y + 12, 98, 32, 9, i == tab ? ui_accent() : UI_CARD, 255);
        if (i != tab)
            gfx_round_frame(s, tx, y + 12, 98, 32, 9, UI_LINE, 255);
        char label[24];
        int n = 0;
        if (i == TAB_UPDATES)
            for (int k = 0; k < pkg_count; k++)
                n += has_update(&pkgs[k]);
        ksnprintf(label, sizeof label, n ? "%s %d" : "%s", tabs[i], n);
        gfx_text(s, tx + (98 - gfx_text_width(label)) / 2, y + 20, label, i == tab ? 0xFFFFFF : UI_TEXT);
    }
    int sx = px + TABS * 104 + 8;
    ui_field(s, sx, y + 13, px + pw - sx, search_len ? search : 0, "Search apps", 0);
    int f = featured();
    if (f >= 0) {
        struct package *p = &pkgs[f];
        int fy = y + TOP_H;
        gfx_round(s, px, fy, pw, FEATURE_H, 14, gfx_mix(ui_accent(), 0x000000, 90), 255);
        gfx_vgradient(s, px + 10, fy + 10, pw / 2, FEATURE_H - 20, gfx_mix(ui_accent(), 0x000000, 90),
                      gfx_mix(ui_accent(), 0x000000, 140));
        gfx_round(s, px, fy, pw, FEATURE_H, 14, ui_accent(), 60);
        gfx_star(s, px + pw - 70, fy + 40, 30, 0xFFF0A0, 0xF09628);
        app_icon(s, px + 20, fy + 24, 68, p->name);
        gfx_text(s, px + 108, fy + 18, "Featured", 0xD8E2FF);
        gfx_text_big(s, px + 108, fy + 36, p->name, 0xFFFFFF, 2);
        ui_text_fit(s, px + 108, fy + 74, pw - 260, p->description, 0xD8E2FF);
        ui_button(s, px + pw - 140, fy + 78, 110, 28, action(p, working), 0);
        ui_title(s, px, fy + FEATURE_H + 10, "Popular Apps");
    }
    int shown = 0;
    for (int i = 0; i < pkg_count; i++) {
        struct package *p = &pkgs[i];
        if (!matches(p))
            continue;
        int cx, cy, cw;
        if (!card_rect(w, shown, &cx, &cy, &cw))
            break;
        card(s, x + cx, y + cy, cw, p, working);
        shown++;
    }
    if (!shown)
        gfx_text(s, px, y + list_y() + 10, tab == TAB_UPDATES ? "Everything is up to date." : "No packages found.",
                 UI_DIM);
}

static void software_click(struct window *w, int x, int y) {
    if (x < SIDE_W) {
        if (ui_hit(x, y, 0, 68, SIDE_W, 30))
            category = -1;
        for (int i = 0; i < cat_count; i++)
            if (ui_hit(x, y, 0, 100 + i * 32, SIDE_W, 30))
                category = i;
        refresh();
        return;
    }
    int px = SIDE_W + 16, pw = w->w - SIDE_W - 32;
    for (int i = 0; i < TABS; i++)
        if (ui_hit(x, y, px + i * 104, 12, 98, 32)) {
            tab = i;
            refresh();
            return;
        }
    int f = featured();
    if (f >= 0 && ui_hit(x, y, px + pw - 140, TOP_H + 78, 110, 28) && !busy()) {
        run_pkg(pkgs[f].installed[0] && !has_update(&pkgs[f]) ? "remove" : "install", pkgs[f].name);
        return;
    }
    int shown = 0;
    for (int i = 0; i < pkg_count; i++) {
        struct package *p = &pkgs[i];
        if (!matches(p))
            continue;
        int cx, cy, cw;
        if (!card_rect(w, shown, &cx, &cy, &cw))
            break;
        if (ui_hit(x, y, cx + cw - BTN_W - 10, cy + 8, BTN_W, BTN_H) && !busy())
            run_pkg(p->installed[0] && !has_update(p) ? "remove" : "install", p->name);
        shown++;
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
    struct window *w = wm_create("Software", x, y, 860, 500);
    w->draw = software_draw;
    w->click = software_click;
    w->key = software_key;
    w->min_w = 640;
    w->min_h = 380;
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

static void updates_draw(struct window *w, struct surface *s, int x, int y) {
    busy();
    ui_background(s, x, y, w->w, w->h);
    gfx_circle(s, x + 90, y + 100, 58, gfx_mix(UI_BG, ui_accent(), 40));
    ui_refresh_icon(s, x + 90, y + 100, 38, ui_accent());
    ui_title(s, x + 180, y + 46, "System Update");
    char line[96];
    if (!last_check[0]) {
        gfx_text(s, x + 180, y + 76, "Not checked yet.", UI_DIM);
    } else if (check_count == 0) {
        gfx_text(s, x + 180, y + 76, "Your system is up to date!", UI_GOOD);
    } else {
        ksnprintf(line, sizeof line, "%d package update%s available.", check_count, check_count == 1 ? "" : "s");
        gfx_text(s, x + 180, y + 76, line, UI_WARN);
    }
    if (last_check[0]) {
        ksnprintf(line, sizeof line, "Last checked: %s", last_check);
        gfx_text(s, x + 180, y + 100, line, UI_DIM);
    }
    ui_button(s, x + 180, y + 130, 170, 32, "Check for Updates", 1);
    if (check_count)
        ui_button(s, x + 360, y + 130, 120, 32, busy_pid ? "Installing" : "Install All", 0);
    gfx_fill(s, x + 20, y + 196, w->w - 40, 1, UI_LINE);
    gfx_text(s, x + 20, y + 212, "Automatic update check", UI_TEXT);
    gfx_text(s, x + 20, y + 232, "Runs after every sign-in.", UI_DIM);
    ui_toggle(s, x + w->w - 70, y + 214, settings.autoupdate);
    gfx_text(s, x + 20, y + 262, "Packages are verified with SHA-256 before install.", UI_DIM);
}

static void updates_click(struct window *w, int x, int y) {
    if (ui_hit(x, y, 180, 130, 170, 32))
        check_updates();
    if (ui_hit(x, y, w->w - 74, 210, 48, 30)) {
        settings.autoupdate = !settings.autoupdate;
        settings_save();
    }
    if (check_count && ui_hit(x, y, 360, 130, 120, 32) && !busy())
        for (int i = 0; i < pkg_count; i++)
            if (has_update(&pkgs[i])) {
                run_pkg("install", pkgs[i].name);
                break;
            }
}

void updates_check_now(void) {
    check_updates();
    if (check_count)
        notify("%d software update%s available", check_count, check_count == 1 ? "" : "s");
}

struct window *updates_create(int x, int y) {
    struct window *w = wm_create("Updates", x, y, 540, 300);
    w->draw = updates_draw;
    w->click = updates_click;
    w->resizable = 0;
    return w;
}
