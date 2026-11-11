#include <gui/taskbar.h>
#include <gui/window_manager.h>
#include <gui/launcher.h>
#include <gui/icons.h>
#include <gui/settings.h>
#include <drivers/rtc.h>
#include <arch/power.h>
#include <lib/printf.h>
#include <lib/string.h>

#define START_W     96
#define BUTTON_W    120
#define MENU_W      220
#define MENU_ITEM_H 28
#define DESK_W      26
#define CLOCK_W     180

static int open;
static uint32_t last_clock;

static int items(void) {
    return app_count() + 2;
}

int menu_is_open(void) {
    return open;
}

void menu_close(void) {
    open = 0;
}

static int menu_top(struct surface *back) {
    return back->h - TASKBAR_H - items() * MENU_ITEM_H - 34;
}

void menu_draw(struct surface *back, int mx, int my) {
    int y = menu_top(back);
    int h = items() * MENU_ITEM_H + 34;
    gfx_fill(back, 8, y + 4, MENU_W, h, rgb(10, 20, 35));
    gfx_fill(back, 4, y, MENU_W, h, rgb(245, 246, 250));
    gfx_vgradient(back, 4, y, MENU_W, 28, theme_color(0), theme_color(1));
    gfx_text(back, 14, y + 6, settings.hostname, rgb(255, 255, 255));
    for (int i = 0; i < items(); i++) {
        int iy = y + 32 + i * MENU_ITEM_H;
        if (mx >= 4 && mx < 4 + MENU_W && my >= iy && my < iy + MENU_ITEM_H)
            gfx_fill(back, 6, iy, MENU_W - 4, MENU_ITEM_H, rgb(200, 215, 240));
        const char *label;
        if (i < app_count()) {
            const struct app *a = app_get(i);
            label = a->name;
            const uint32_t *px = icon_find(a->icon);
            if (px) {
                uint32_t small[16 * 16];
                for (int r = 0; r < 16; r++)
                    for (int c = 0; c < 16; c++)
                        small[r * 16 + c] = px[r * 2 * ICON_SIZE + c * 2];
                gfx_icon(back, 14, iy + 6, small, 16);
            }
        } else {
            label = i == app_count() ? "Reboot" : "Shut down";
            gfx_fill(back, 14, iy + 8, 12, 12, rgb(200, 80, 70));
        }
        gfx_text(back, 38, iy + 6, label, rgb(25, 30, 40));
    }
    gfx_frame(back, 3, y - 1, MENU_W + 2, h + 2, rgb(20, 30, 50));
}

int menu_click(struct surface *back, int x, int y) {
    int top = menu_top(back) + 32;
    if (x < 4 || x >= 4 + MENU_W || y < top || y >= top + items() * MENU_ITEM_H)
        return 0;
    int i = (y - top) / MENU_ITEM_H;
    open = 0;
    if (i < app_count())
        app_launch(i);
    else if (i == app_count())
        power_reboot();
    else
        power_shutdown();
    return 1;
}

static void local_time(struct rtc_time *t) {
    uint32_t now = time_now() + (uint32_t)(settings.tz_minutes * 60);
    uint32_t days = now / 86400, secs = now % 86400;
    static const int mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int year = 1970;
    for (;;) {
        int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
        if (days < (uint32_t)(leap ? 366 : 365))
            break;
        days -= leap ? 366 : 365;
        year++;
    }
    int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    int month = 0;
    while (month < 11 && days >= (uint32_t)(mdays[month] + (month == 1 && leap))) {
        days -= mdays[month] + (month == 1 && leap);
        month++;
    }
    t->year = year;
    t->month = month + 1;
    t->day = (int)days + 1;
    t->hour = (int)(secs / 3600);
    t->minute = (int)(secs / 60 % 60);
    t->second = (int)(secs % 60);
}

static int desks_left(struct surface *back) {
    return back->w - CLOCK_W - DESKTOPS * (DESK_W + 4);
}

int taskbar_desktop_at(struct surface *back, int x) {
    int left = desks_left(back);
    if (x < left)
        return -1;
    int d = (x - left) / (DESK_W + 4);
    return d < DESKTOPS && (x - left) % (DESK_W + 4) < DESK_W ? d : -1;
}

int taskbar_clock_changed(void) {
    uint32_t now = time_now();
    if (now == last_clock)
        return 0;
    last_clock = now;
    return 1;
}

void taskbar_draw(struct surface *back) {
    int y = back->h - TASKBAR_H;
    gfx_vgradient(back, 0, y, back->w, TASKBAR_H, rgb(40, 48, 62), rgb(22, 27, 36));
    gfx_fill(back, 0, y, back->w, 1, rgb(90, 100, 120));
    gfx_fill(back, 6, y + 4, START_W - 8, TASKBAR_H - 8, open ? theme_color(1) : theme_color(0));
    gfx_text(back, 14, y + 7, "MiniOS", rgb(255, 255, 255));
    int x = START_W + 8;
    struct window *focus = wm_focus();
    for (int i = 0; i < wm_window_count(); i++) {
        struct window *w = wm_window(i);
        if (w->visible && w->desktop != wm_desktop())
            continue;
        if (x + BUTTON_W > desks_left(back) - 8)
            break;
        uint32_t c = w == focus && wm_on_screen(w) ? rgb(90, 105, 130) : rgb(55, 63, 80);
        gfx_fill(back, x, y + 4, BUTTON_W, TASKBAR_H - 8, c);
        gfx_clip(back, x, y, BUTTON_W - 4, TASKBAR_H);
        gfx_text(back, x + 6, y + 7, w->title, w->visible ? rgb(255, 255, 255) : rgb(160, 165, 175));
        gfx_noclip(back);
        x += BUTTON_W + 6;
    }
    for (int d = 0; d < DESKTOPS; d++) {
        int dx = desks_left(back) + d * (DESK_W + 4);
        int used = 0;
        for (int i = 0; i < wm_window_count(); i++)
            used |= wm_window(i)->visible && wm_window(i)->desktop == d;
        gfx_fill(back, dx, y + 4, DESK_W, TASKBAR_H - 8, d == wm_desktop() ? theme_color(0) : rgb(55, 63, 80));
        char label[2] = { (char)('1' + d), 0 };
        gfx_text(back, dx + 9, y + 7, label, used ? rgb(255, 255, 255) : rgb(150, 155, 170));
    }
    struct rtc_time t;
    local_time(&t);
    char clock[32];
    ksnprintf(clock, sizeof clock, "%04d-%02d-%02d %02d:%02d:%02d", t.year, t.month, t.day, t.hour, t.minute, t.second);
    gfx_text(back, back->w - 8 * 19 - 10, y + 7, clock, rgb(230, 230, 230));
}

int taskbar_click(struct surface *back, int x, int y) {
    (void)y;
    if (x < START_W) {
        open = !open;
        return 1;
    }
    int d = taskbar_desktop_at(back, x);
    if (d >= 0) {
        wm_switch_desktop(d);
        return 1;
    }
    int i = (x - START_W - 8) / (BUTTON_W + 6);
    if (x < START_W + 8 || (x - START_W - 8) % (BUTTON_W + 6) >= BUTTON_W || x > desks_left(back) - 8)
        return 0;
    int seen = 0;
    for (int k = 0; k < wm_window_count(); k++) {
        struct window *w = wm_window(k);
        if (w->visible && w->desktop != wm_desktop())
            continue;
        if (seen++ == i) {
            wm_toggle(w);
            return 1;
        }
    }
    return 0;
}
