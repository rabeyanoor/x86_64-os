#include <gui/taskbar.h>
#include <gui/window_manager.h>
#include <gui/launcher.h>
#include <gui/icons.h>
#include <gui/settings.h>
#include <gui/session.h>
#include <drivers/rtc.h>
#include <arch/power.h>
#include <lib/printf.h>
#include <lib/string.h>

#define DOCK_CELL   52
#define DOCK_H      60
#define DOCK_PAD    10
#define LOGO_W      120
#define WS_W        28
#define WS_GAP      6
#define POWER_W     30
#define MENU_W      300
#define MENU_ITEM_H 30
#define MENU_HEAD_H 64
#define MAX_DOCK    (MAX_WINDOWS + 16)

enum { DOCK_START, DOCK_APP, DOCK_WINDOW };

struct dock_item {
    int kind;
    int app;
    struct window *win;
};

static int open;
static uint32_t last_clock;
static struct dock_item dock[MAX_DOCK];
static int dock_count;

static const char *const days[7] = { "Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed" };
static const char *const months[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
};

int menu_is_open(void) {
    return open;
}

void menu_close(void) {
    open = 0;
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
    for (int i = 0; i < app_count() && dock_count < MAX_DOCK; i++)
        dock[dock_count++] = (struct dock_item){ DOCK_APP, i, app_window(i) };
    for (int i = 0; i < wm_window_count() && dock_count < MAX_DOCK; i++) {
        struct window *w = wm_window(i);
        if (!claimed(w))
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
    gfx_round(back, x, y - 30, w, 24, 8, rgb(14, 20, 42), 230);
    gfx_round_frame(back, x, y - 30, w, 24, 8, rgb(90, 120, 200), 200);
    gfx_text(back, x + 10, y - 26, text, rgb(235, 240, 255));
}

static void draw_dock(struct surface *back, int mx, int my) {
    build_dock();
    int x0 = dock_x(back), y0 = dock_y(back);
    gfx_round(back, x0, y0, dock_w(), DOCK_H, 18, rgb(14, 20, 44), 175);
    gfx_round_frame(back, x0, y0, dock_w(), DOCK_H, 18, rgb(110, 140, 230), 120);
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

void topbar_draw(struct surface *back, int mx, int my) {
    gfx_blend(back, 0, 0, back->w, TOPBAR_H, rgb(8, 12, 30), 190);
    gfx_blend(back, 0, TOPBAR_H - 1, back->w, 1, rgb(110, 130, 210), 90);
    int hot = my < TOPBAR_H && mx < LOGO_W;
    if (hot || open)
        gfx_round(back, 4, 3, LOGO_W - 8, TOPBAR_H - 6, 8, theme_color(0), open ? 150 : 80);
    gfx_star(back, 20, TOPBAR_H / 2, 10, rgb(255, 236, 150), rgb(240, 150, 40));
    gfx_text(back, 36, (TOPBAR_H - 16) / 2, "x86_64-os", rgb(240, 244, 255));

    struct rtc_time t;
    int wd;
    clock_local(&t, &wd);
    char clock[48];
    ksnprintf(clock, sizeof clock, "%s %s %d   %02d:%02d:%02d", days[wd], months[t.month - 1], t.day,
              t.hour, t.minute, t.second);
    gfx_text(back, (back->w - gfx_text_width(clock)) / 2, (TOPBAR_H - 16) / 2, clock, rgb(240, 244, 255));

    for (int d = 0; d < DESKTOPS; d++) {
        int x = ws_left(back) + d * (WS_W + WS_GAP);
        int used = 0;
        for (int i = 0; i < wm_window_count(); i++)
            used |= wm_window(i)->visible && wm_window(i)->desktop == d;
        int cur = d == wm_desktop();
        gfx_round(back, x, 5, WS_W, TOPBAR_H - 10, 7, cur ? theme_color(0) : rgb(60, 72, 120), cur ? 230 : 120);
        char label[2] = { (char)('1' + d), 0 };
        gfx_text(back, x + 10, (TOPBAR_H - 16) / 2, label,
                 cur || used ? rgb(255, 255, 255) : rgb(150, 160, 190));
    }
    gfx_text(back, ws_left(back) - gfx_text_width(settings.hostname) - 18, (TOPBAR_H - 16) / 2,
             settings.hostname, rgb(190, 200, 230));
    int px = power_x(back), cy = TOPBAR_H / 2;
    if (my < TOPBAR_H && mx >= px && mx < px + POWER_W)
        gfx_round(back, px, 3, POWER_W, TOPBAR_H - 6, 8, rgb(220, 80, 90), 140);
    int ccx = px + POWER_W / 2, ccy = cy + 1;
    for (int dy = -7; dy <= 7; dy++)
        for (int dx = -7; dx <= 7; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= 49 && d2 >= 25 && !(dy < 0 && dx >= -2 && dx <= 2))
                gfx_fill(back, ccx + dx, ccy + dy, 1, 1, rgb(235, 240, 255));
        }
    gfx_fill(back, ccx - 1, ccy - 9, 2, 8, rgb(235, 240, 255));
}

void taskbar_draw(struct surface *back, int mx, int my) {
    topbar_draw(back, mx, my);
    draw_dock(back, mx, my);
}

static int items(void) {
    return app_count() + 3;
}

static int menu_x(struct surface *back) {
    build_dock();
    return dock_x(back);
}

static int menu_h(void) {
    return MENU_HEAD_H + items() * MENU_ITEM_H + 16;
}

static int menu_y(struct surface *back) {
    return dock_y(back) - 10 - menu_h();
}

void menu_draw(struct surface *back, int mx, int my) {
    int x = menu_x(back), y = menu_y(back), h = menu_h();
    gfx_round(back, x + 6, y + 8, MENU_W, h, 16, rgb(0, 0, 0), 90);
    gfx_round(back, x, y, MENU_W, h, 16, rgb(12, 18, 42), 225);
    gfx_round_frame(back, x, y, MENU_W, h, 16, rgb(110, 140, 230), 150);
    gfx_circle(back, x + 34, y + 32, 18, theme_color(0));
    gfx_circle(back, x + 34, y + 27, 6, rgb(235, 240, 255));
    gfx_round(back, x + 24, y + 35, 20, 9, 4, rgb(235, 240, 255), 255);
    gfx_text(back, x + 62, y + 14, session_name(), rgb(245, 248, 255));
    gfx_text(back, x + 62, y + 34, settings.hostname, rgb(150, 165, 210));
    gfx_blend(back, x + 14, y + MENU_HEAD_H - 4, MENU_W - 28, 1, rgb(110, 140, 230), 90);
    for (int i = 0; i < items(); i++) {
        int iy = y + MENU_HEAD_H + i * MENU_ITEM_H;
        if (i == app_count())
            gfx_blend(back, x + 14, iy + 2, MENU_W - 28, 1, rgb(110, 140, 230), 70);
        if (mx >= x + 8 && mx < x + MENU_W - 8 && my >= iy && my < iy + MENU_ITEM_H)
            gfx_round(back, x + 8, iy + 2, MENU_W - 16, MENU_ITEM_H - 4, 8, theme_color(0), 150);
        const char *label;
        if (i < app_count()) {
            const struct app *a = app_get(i);
            label = a->name;
            if (icon_find(a->icon))
                small_icon(back, x + 20, iy + 7, icon_find(a->icon));
        } else {
            static const char *const power[] = { "Lock screen", "Restart", "Shut down" };
            static const uint32_t dots[] = { 0x5AB4F0, 0xF0B43C, 0xE6505A };
            label = power[i - app_count()];
            gfx_circle(back, x + 28, iy + 15, 6, dots[i - app_count()]);
        }
        gfx_text(back, x + 46, iy + 7, label, rgb(232, 238, 255));
    }
}

int menu_click(struct surface *back, int x, int y) {
    int mx0 = menu_x(back), top = menu_y(back) + MENU_HEAD_H;
    if (x < mx0 + 8 || x >= mx0 + MENU_W - 8 || y < top || y >= top + items() * MENU_ITEM_H)
        return 0;
    int i = (y - top) / MENU_ITEM_H;
    open = 0;
    if (i < app_count())
        app_launch(i);
    else if (i == app_count())
        session_lock();
    else if (i == app_count() + 1)
        power_reboot();
    else
        power_shutdown();
    return 1;
}

int menu_inside(struct surface *back, int x, int y) {
    int mx0 = menu_x(back), my0 = menu_y(back);
    return x >= mx0 && x < mx0 + MENU_W && y >= my0 && y < my0 + menu_h();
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
            open = !open;
        } else if (x >= power_x(back) && x < power_x(back) + POWER_W) {
            open = 1;
        } else {
            int d = taskbar_desktop_at(back, x, y);
            if (d >= 0)
                wm_switch_desktop(d);
        }
        return 1;
    }
    build_dock();
    int i = dock_at(back, x, y);
    if (i < 0)
        return 0;
    struct dock_item *d = &dock[i];
    if (d->kind == DOCK_START)
        open = !open;
    else if (d->win)
        wm_toggle(d->win);
    else
        app_launch(d->app);
    return 1;
}
