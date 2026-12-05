#include <gui/taskbar.h>
#include <gui/window_manager.h>
#include <gui/launcher.h>
#include <gui/icons.h>
#include <gui/settings.h>
#include <gui/session.h>
#include <gui/ui.h>
#include <drivers/rtc.h>
#include <drivers/input.h>
#include <drivers/serial.h>
#include <arch/power.h>
#include <net/net.h>
#include <lib/printf.h>
#include <lib/string.h>

#define DOCK_CELL   52
#define DOCK_H      60
#define DOCK_PAD    10
#define LOGO_W      120
#define GRID_W      34
#define WS_W        28
#define WS_GAP      6
#define POWER_W     30
#define NET_W       26
#define MENU_W      580
#define MENU_H      452
#define MENU_SIDE   170
#define MENU_ROW    32
#define MENU_ROWS   9
#define MAX_DOCK    (MAX_WINDOWS + 16)

enum { DOCK_START, DOCK_APP, DOCK_WINDOW };
enum { POWER_LOCK, POWER_RESTART, POWER_OFF, POWER_BUTTONS };

struct dock_item {
    int kind;
    int app;
    struct window *win;
};

static int open, from_top;
static uint32_t last_clock;
static struct dock_item dock[MAX_DOCK];
static int dock_count;
static int category = -1;
static char query[24];
static int query_len;

static const char *const days[7] = { "Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed" };
static const char *const months[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
};
static const char *const power_labels[POWER_BUTTONS] = { "Lock", "Restart", "Shut Down" };
static const uint32_t power_dots[POWER_BUTTONS] = { 0x5AB4F0, 0xF0B43C, 0xE6505A };
static const uint32_t category_dots[CATEGORIES] = { 0x4FC98A, 0xA06EE6, 0x5AB4F0, 0xF0B43C, 0xE070C0, 0x8C98BE };

int menu_is_open(void) {
    return open;
}

static void menu_reset(void) {
    category = -1;
    query_len = 0;
    query[0] = 0;
}

void menu_close(void) {
    open = 0;
}

static void menu_toggle(int top) {
    open = !open;
    from_top = top;
    menu_reset();
    if (open && wm_overview_open())
        wm_overview(0);
    if (open)
        serial_write("menu: open\n");
}

static int ends_with(const char *s, const char *tail) {
    uint64_t n = strlen(s), m = strlen(tail);
    return n >= m && strcmp(s + n - m, tail) == 0;
}

static struct window *app_window(int index) {
    const struct app *a = app_get(index);
    if (a->window)
        return a->window;
    for (int i = 0; i < wm_window_count(); i++) {
        struct window *w = wm_window(i);
        if (w->owner && ends_with(w->title, a->name))
            return w;
    }
    return 0;
}

static int claimed(struct window *w) {
    for (int i = 0; i < app_count(); i++)
        if (app_window(i) == w)
            return 1;
    return 0;
}

static void build_dock(void) {
    dock_count = 0;
    dock[dock_count++] = (struct dock_item){ DOCK_START, -1, 0 };
    for (int i = 0; i < app_count() && dock_count < MAX_DOCK; i++) {
        struct window *w = app_window(i);
        if ((app_get(i)->flags & APP_DOCK) || (w && w->visible))
            dock[dock_count++] = (struct dock_item){ DOCK_APP, i, w };
    }
    for (int i = 0; i < wm_window_count() && dock_count < MAX_DOCK; i++) {
        struct window *w = wm_window(i);
        if (!claimed(w) && w->visible)
            dock[dock_count++] = (struct dock_item){ DOCK_WINDOW, -1, w };
    }
}

static int dock_w(void) {
    return dock_count * DOCK_CELL + 2 * DOCK_PAD;
}

static int dock_x(struct surface *back) {
    return (back->w - dock_w()) / 2;
}

static int dock_y(struct surface *back) {
    return back->h - TASKBAR_H + (TASKBAR_H - DOCK_H) / 2;
}

static int dock_at(struct surface *back, int x, int y) {
    int dx = dock_x(back) + DOCK_PAD, dy = dock_y(back);
    if (y < dy || y >= dy + DOCK_H || x < dx || x >= dx + dock_count * DOCK_CELL)
        return -1;
    return (x - dx) / DOCK_CELL;
}

static void small_icon(struct surface *back, int x, int y, const uint32_t *px) {
    uint32_t small[16 * 16];
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++)
            small[r * 16 + c] = px[r * 2 * ICON_SIZE + c * 2];
    gfx_icon(back, x, y, small, 16);
}

static const char *item_name(const struct dock_item *d) {
    if (d->kind == DOCK_START)
        return "Applications";
    if (d->kind == DOCK_APP)
        return app_get(d->app)->name;
    return d->win->title;
}

static void draw_tooltip(struct surface *back, int cx, int y, const char *text) {
    int w = gfx_text_width(text) + 20, x = cx - w / 2;
    if (x < 4)
        x = 4;
    if (x + w > back->w - 4)
        x = back->w - 4 - w;
    ui_glass(back, x, y - 30, w, 24, 8, 235);
    gfx_text(back, x + 10, y - 26, text, UI_GLASS_TEXT);
}

static void draw_dock(struct surface *back, int mx, int my) {
    build_dock();
    int x0 = dock_x(back), y0 = dock_y(back);
    ui_glass(back, x0, y0, dock_w(), DOCK_H, 18, 180);
    gfx_blend(back, x0 + 18, y0 + 1, dock_w() - 36, 1, rgb(200, 215, 255), 60);
    int hover = dock_at(back, mx, my);
    struct window *focus = wm_focus();
    for (int i = 0; i < dock_count; i++) {
        struct dock_item *d = &dock[i];
        int cx = x0 + DOCK_PAD + i * DOCK_CELL, cy = y0 + 6;
        int active = d->kind == DOCK_START ? open : d->win && d->win == focus && wm_on_screen(d->win);
        if (i == hover || active)
            gfx_round(back, cx + 2, cy, DOCK_CELL - 4, 44, 12, active ? theme_color(0) : rgb(120, 150, 230),
                      active ? 120 : 70);
        int ix = cx + (DOCK_CELL - ICON_SIZE) / 2, iy = cy + 6;
        if (d->kind == DOCK_START) {
            gfx_star(back, cx + DOCK_CELL / 2, cy + 22, 17, rgb(255, 236, 150), rgb(240, 150, 40));
        } else if (d->kind == DOCK_APP && icon_find(app_get(d->app)->icon)) {
            gfx_icon(back, ix, iy, icon_find(app_get(d->app)->icon), ICON_SIZE);
        } else {
            gfx_round(back, ix, iy, ICON_SIZE, ICON_SIZE, 8, theme_color(1), 255);
            char letter[2] = { d->win && d->win->title[0] ? d->win->title[0] : '?', 0 };
            gfx_text(back, ix + 12, iy + 8, letter, rgb(255, 255, 255));
        }
        if (d->win && d->win->visible) {
            int on = wm_on_screen(d->win);
            gfx_round(back, cx + DOCK_CELL / 2 - (on ? 8 : 3), y0 + DOCK_H - 7, on ? 16 : 6, 4, 2,
                      on ? rgb(120, 180, 255) : rgb(150, 160, 190), 255);
        }
    }
    if (hover >= 0 && !open)
        draw_tooltip(back, x0 + DOCK_PAD + hover * DOCK_CELL + DOCK_CELL / 2, y0, item_name(&dock[hover]));
}

void clock_local(struct rtc_time *t, int *weekday) {
    uint32_t now = time_now() + (uint32_t)(settings.tz_minutes * 60);
    uint32_t days_total = now / 86400, secs = now % 86400;
    *weekday = (int)(days_total % 7);
    uint32_t d = days_total;
    static const int mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int year = 1970;
    for (;;) {
        int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
        if (d < (uint32_t)(leap ? 366 : 365))
            break;
        d -= leap ? 366 : 365;
        year++;
    }
    int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    int month = 0;
    while (month < 11 && d >= (uint32_t)(mdays[month] + (month == 1 && leap))) {
        d -= mdays[month] + (month == 1 && leap);
        month++;
    }
    t->year = year;
    t->month = month + 1;
    t->day = (int)d + 1;
    t->hour = (int)(secs / 3600);
    t->minute = (int)(secs / 60 % 60);
    t->second = (int)(secs % 60);
}

static int power_x(struct surface *back) {
    return back->w - POWER_W - 8;
}

static int ws_left(struct surface *back) {
    return power_x(back) - 16 - DESKTOPS * (WS_W + WS_GAP);
}

static int net_x(struct surface *back) {
    return ws_left(back) - NET_W - 12;
}

int taskbar_desktop_at(struct surface *back, int x, int y) {
    if (y >= TOPBAR_H)
        return -1;
    int left = ws_left(back);
    if (x < left)
        return -1;
    int d = (x - left) / (WS_W + WS_GAP);
    return d < DESKTOPS && (x - left) % (WS_W + WS_GAP) < WS_W ? d : -1;
}

int taskbar_clock_changed(void) {
    uint32_t now = time_now();
    if (now == last_clock)
        return 0;
    last_clock = now;
    return 1;
}

static void draw_grid_button(struct surface *back, int mx, int my) {
    int x = LOGO_W, hot = my < TOPBAR_H && mx >= x && mx < x + GRID_W;
    if (hot || wm_overview_open())
        gfx_round(back, x + 2, 3, GRID_W - 4, TOPBAR_H - 6, 8, theme_color(0), wm_overview_open() ? 160 : 80);
    for (int r = 0; r < 2; r++)
        for (int c = 0; c < 2; c++)
            gfx_round(back, x + 9 + c * 9, 8 + r * 8, 7, 6, 2, UI_GLASS_TEXT, 230);
}

static void draw_network(struct surface *back) {
    int x = net_x(back), base = TOPBAR_H - 9;
    uint32_t on = net_cfg.up ? UI_GLASS_TEXT : UI_GLASS_DIM;
    for (int i = 0; i < 4; i++)
        gfx_fill(back, x + 3 + i * 5, base - 3 - i * 3, 3, 3 + i * 3, i < 3 || net_cfg.up ? on : UI_GLASS_DIM);
    if (!net_cfg.up) {
        for (int i = 0; i < 7; i++) {
            gfx_fill(back, x + 14 + i, base - 13 + i, 2, 1, UI_BAD);
            gfx_fill(back, x + 20 - i, base - 13 + i, 2, 1, UI_BAD);
        }
    }
    if (settings.firewall)
        ui_shield(back, x + NET_W - 2, 9, 8, UI_GOOD);
}

void topbar_draw(struct surface *back, int mx, int my) {
    gfx_blend(back, 0, 0, back->w, TOPBAR_H, UI_GLASS, settings.mode == MODE_CONTRAST ? 255 : 195);
    gfx_blend(back, 0, TOPBAR_H - 1, back->w, 1, UI_GLASS_EDGE, 110);
    int hot = my < TOPBAR_H && mx < LOGO_W;
    if (hot || (open && from_top))
        gfx_round(back, 4, 3, LOGO_W - 8, TOPBAR_H - 6, 8, theme_color(0), open ? 150 : 80);
    gfx_star(back, 20, TOPBAR_H / 2, 10, rgb(255, 236, 150), rgb(240, 150, 40));
    gfx_text(back, 36, (TOPBAR_H - 16) / 2, "x86_64-os", UI_GLASS_TEXT);
    draw_grid_button(back, mx, my);

    struct rtc_time t;
    int wd;
    clock_local(&t, &wd);
    char clock[48];
    ksnprintf(clock, sizeof clock, "%s %s %d   %02d:%02d:%02d", days[wd], months[t.month - 1], t.day,
              t.hour, t.minute, t.second);
    gfx_text(back, (back->w - gfx_text_width(clock)) / 2, (TOPBAR_H - 16) / 2, clock, UI_GLASS_TEXT);

    for (int d = 0; d < DESKTOPS; d++) {
        int x = ws_left(back) + d * (WS_W + WS_GAP);
        int used = 0;
        for (int i = 0; i < wm_window_count(); i++)
            used |= wm_window(i)->visible && wm_window(i)->desktop == d;
        int cur = d == wm_desktop();
        gfx_round(back, x, 5, WS_W, TOPBAR_H - 10, 7, cur ? theme_color(0) : UI_GLASS_EDGE, cur ? 230 : 110);
        char label[2] = { (char)('1' + d), 0 };
        gfx_text(back, x + 10, (TOPBAR_H - 16) / 2, label, cur ? rgb(255, 255, 255) : used ? UI_GLASS_TEXT : UI_GLASS_DIM);
    }
    draw_network(back);
    gfx_text(back, net_x(back) - gfx_text_width(settings.hostname) - 14, (TOPBAR_H - 16) / 2, settings.hostname,
             UI_GLASS_DIM);
    int px = power_x(back), cy = TOPBAR_H / 2;
    if (my < TOPBAR_H && mx >= px && mx < px + POWER_W)
        gfx_round(back, px, 3, POWER_W, TOPBAR_H - 6, 8, rgb(220, 80, 90), 140);
    int ccx = px + POWER_W / 2, ccy = cy + 1;
    uint32_t ink = UI_GLASS_TEXT;
    for (int dy = -7; dy <= 7; dy++)
        for (int dx = -7; dx <= 7; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= 49 && d2 >= 25 && !(dy < 0 && dx >= -2 && dx <= 2))
                gfx_fill(back, ccx + dx, ccy + dy, 1, 1, ink);
        }
    gfx_fill(back, ccx - 1, ccy - 9, 2, 8, ink);
}

void taskbar_draw(struct surface *back, int mx, int my) {
    topbar_draw(back, mx, my);
    draw_dock(back, mx, my);
}

static int menu_x(struct surface *back) {
    if (from_top)
        return 8;
    build_dock();
    int x = (back->w - MENU_W) / 2;
    return x < 8 ? 8 : x;
}

static int menu_y(struct surface *back) {
    return from_top ? TOPBAR_H + 6 : dock_y(back) - 10 - MENU_H;
}

static int lower(int c) {
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int contains(const char *hay, const char *needle) {
    if (!*needle)
        return 1;
    for (; *hay; hay++) {
        int k = 0;
        while (needle[k] && lower(hay[k]) == lower(needle[k]))
            k++;
        if (!needle[k])
            return 1;
    }
    return 0;
}

static int visible_apps(int *out, int max) {
    int n = 0;
    for (int i = 0; i < app_count() && n < max; i++) {
        const struct app *a = app_get(i);
        if (category >= 0 && a->category != category)
            continue;
        if (!contains(a->name, query) && !contains(a->icon, query) && !contains(app_category_name(a->category), query))
            continue;
        out[n++] = i;
    }
    return n;
}

static int category_used(int c) {
    for (int i = 0; i < app_count(); i++)
        if (app_get(i)->category == c)
            return 1;
    return 0;
}

static int side_rows(int *cats) {
    int n = 0;
    cats[n++] = -1;
    for (int c = 0; c < CATEGORIES; c++)
        if (category_used(c))
            cats[n++] = c;
    return n;
}

static int list_x(int x) { return x + MENU_SIDE + 24; }
static int list_y(int y) { return y + 70; }
static int col_w(void) { return (MENU_W - MENU_SIDE - 40) / 2; }
static int power_bx(int x, int i) { return x + MENU_W - 16 - (POWER_BUTTONS - i) * 112; }

void menu_draw(struct surface *back, int mx, int my) {
    int x = menu_x(back), y = menu_y(back);
    gfx_round(back, x + 6, y + 8, MENU_W, MENU_H, 16, rgb(0, 0, 0), 90);
    ui_glass(back, x, y, MENU_W, MENU_H, 16, 238);
    gfx_round(back, x + 16, y + 16, MENU_W - 32, 34, 10, UI_SIDE, 230);
    gfx_round_frame(back, x + 16, y + 16, MENU_W - 32, 34, 10, theme_color(0), 200);
    gfx_circle(back, x + 36, y + 32, 7, UI_GLASS_DIM);
    gfx_circle(back, x + 36, y + 32, 5, UI_SIDE);
    gfx_fill(back, x + 41, y + 37, 5, 2, UI_GLASS_DIM);
    if (query_len) {
        gfx_text(back, x + 56, y + 25, query, UI_GLASS_TEXT);
        gfx_fill(back, x + 56 + gfx_text_width(query), y + 24, 2, 18, theme_color(0));
    } else {
        gfx_text(back, x + 56, y + 25, "Type to search applications", UI_GLASS_DIM);
    }
    int cats[CATEGORIES + 1];
    int rows = side_rows(cats);
    for (int i = 0; i < rows; i++) {
        int iy = y + 70 + i * 30;
        int hot = ui_hit(mx, my, x + 10, iy, MENU_SIDE, 28), sel = cats[i] == category;
        if (sel || hot)
            gfx_round(back, x + 10, iy, MENU_SIDE, 28, 8, theme_color(0), sel ? 190 : 70);
        uint32_t dot = cats[i] < 0 ? 0x5AA6FF : category_dots[cats[i]];
        gfx_round(back, x + 22, iy + 9, 10, 10, 3, dot, 255);
        gfx_text(back, x + 42, iy + 6, cats[i] < 0 ? "All Apps" : app_category_name(cats[i]),
                 sel ? rgb(255, 255, 255) : UI_GLASS_TEXT);
    }
    gfx_fill(back, x + MENU_SIDE + 14, y + 66, 1, MENU_H - 130, UI_GLASS_EDGE);
    int list[32];
    int n = visible_apps(list, 2 * MENU_ROWS);
    for (int k = 0; k < n; k++) {
        const struct app *a = app_get(list[k]);
        int ax = list_x(x) + (k / MENU_ROWS) * col_w(), ay = list_y(y) + (k % MENU_ROWS) * MENU_ROW;
        if (ui_hit(mx, my, ax - 6, ay, col_w() - 4, MENU_ROW - 2) || (k == 0 && query_len))
            gfx_round(back, ax - 6, ay, col_w() - 4, MENU_ROW - 2, 8, theme_color(0), k == 0 && query_len ? 120 : 150);
        if (icon_find(a->icon))
            small_icon(back, ax + 2, ay + 7, icon_find(a->icon));
        ui_text_fit(back, ax + 26, ay + 7, col_w() - 36, a->name, UI_GLASS_TEXT);
    }
    if (!n)
        gfx_text(back, list_x(x), list_y(y) + 8, "No applications match.", UI_GLASS_DIM);
    int by = y + MENU_H - 52;
    gfx_fill(back, x + 16, by - 8, MENU_W - 32, 1, UI_GLASS_EDGE);
    gfx_circle(back, x + 36, by + 18, 15, theme_color(0));
    gfx_circle(back, x + 36, by + 13, 5, rgb(235, 240, 255));
    gfx_round(back, x + 28, by + 20, 16, 7, 3, rgb(235, 240, 255), 255);
    gfx_text(back, x + 60, by + 2, session_name(), UI_GLASS_TEXT);
    gfx_text(back, x + 60, by + 20, settings.hostname, UI_GLASS_DIM);
    for (int i = 0; i < POWER_BUTTONS; i++) {
        int bx = power_bx(x, i);
        int hot = ui_hit(mx, my, bx, by + 2, 104, 32);
        gfx_round(back, bx, by + 2, 104, 32, 9, hot ? theme_color(0) : UI_SIDE, hot ? 200 : 220);
        gfx_circle(back, bx + 16, by + 18, 5, power_dots[i]);
        gfx_text(back, bx + 28, by + 10, power_labels[i], UI_GLASS_TEXT);
    }
}

static void power(int i) {
    open = 0;
    if (i == POWER_LOCK) {
        session_lock();
    } else if (i == POWER_RESTART) {
        wm_unlock();
        power_reboot();
    } else {
        wm_unlock();
        power_shutdown();
    }
}

static void launch(int index) {
    open = 0;
    char line[64];
    ksnprintf(line, sizeof line, "menu: launch %s\n", app_get(index)->name);
    serial_write(line);
    app_launch(index);
}

int menu_click(struct surface *back, int x, int y) {
    int mx0 = menu_x(back), my0 = menu_y(back);
    int cats[CATEGORIES + 1];
    int rows = side_rows(cats);
    for (int i = 0; i < rows; i++)
        if (ui_hit(x, y, mx0 + 10, my0 + 70 + i * 30, MENU_SIDE, 28)) {
            category = cats[i];
            return 1;
        }
    int list[32];
    int n = visible_apps(list, 2 * MENU_ROWS);
    for (int k = 0; k < n; k++) {
        int ax = list_x(mx0) + (k / MENU_ROWS) * col_w(), ay = list_y(my0) + (k % MENU_ROWS) * MENU_ROW;
        if (ui_hit(x, y, ax - 6, ay, col_w() - 4, MENU_ROW - 2)) {
            launch(list[k]);
            return 1;
        }
    }
    int by = my0 + MENU_H - 52;
    for (int i = 0; i < POWER_BUTTONS; i++)
        if (ui_hit(x, y, power_bx(mx0, i), by + 2, 104, 32)) {
            power(i);
            return 1;
        }
    return 0;
}

void menu_key(int key) {
    if (key == KEY_ESC) {
        open = 0;
    } else if (key == '\n') {
        int list[32];
        if (visible_apps(list, 32) > 0)
            launch(list[0]);
    } else if (key == '\b') {
        if (query_len)
            query[--query_len] = 0;
    } else if (key >= 32 && key < 127 && query_len < (int)sizeof query - 1) {
        query[query_len++] = (char)key;
        query[query_len] = 0;
        category = -1;
    }
}

int menu_inside(struct surface *back, int x, int y) {
    return ui_hit(x, y, menu_x(back), menu_y(back), MENU_W, MENU_H);
}

int taskbar_is_menu_button(struct surface *back, int x, int y) {
    if (y < TOPBAR_H)
        return x < LOGO_W;
    build_dock();
    int i = dock_at(back, x, y);
    return i >= 0 && dock[i].kind == DOCK_START;
}

int taskbar_click(struct surface *back, int x, int y) {
    if (y < TOPBAR_H) {
        if (x < LOGO_W) {
            menu_toggle(1);
        } else if (x < LOGO_W + GRID_W) {
            open = 0;
            wm_overview(!wm_overview_open());
        } else if (x >= power_x(back) && x < power_x(back) + POWER_W) {
            menu_toggle(0);
        } else {
            int d = taskbar_desktop_at(back, x, y);
            if (d >= 0) {
                wm_switch_desktop(d);
                if (wm_overview_open())
                    wm_overview(0);
            }
        }
        return 1;
    }
    build_dock();
    int i = dock_at(back, x, y);
    if (i < 0)
        return 0;
    struct dock_item *d = &dock[i];
    if (d->kind == DOCK_START)
        menu_toggle(0);
    else if (d->win)
        wm_toggle(d->win);
    else
        app_launch(d->app);
    return 1;
}
