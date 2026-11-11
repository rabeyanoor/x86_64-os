#include <gui/desktop.h>
#include <gui/launcher.h>
#include <gui/icons.h>
#include <gui/settings.h>
#include <gui/window_manager.h>
#include <drivers/timer.h>
#include <mm/heap.h>
#include <lib/string.h>

#define CELL_W 96
#define CELL_H 84
#define LEFT   16
#define TOP    16

static struct surface wallpaper;
static int selected = -1;
static uint64_t last_click;
static int painted_theme = -1;

void desktop_init(int w, int h) {
    wallpaper.w = w;
    wallpaper.h = h;
    wallpaper.px = kmalloc((uint64_t)w * h * 4);
    gfx_noclip(&wallpaper);
}

static int icons_per_column(void) {
    int n = (wallpaper.h - TASKBAR_H - TOP) / CELL_H;
    return n > 0 ? n : 1;
}

static void cell(int i, int *x, int *y) {
    *x = LEFT + (i / icons_per_column()) * CELL_W;
    *y = TOP + (i % icons_per_column()) * CELL_H;
}

void desktop_redraw(void) {
    if (!wallpaper.px)
        return;
    struct surface *s = &wallpaper;
    gfx_noclip(s);
    gfx_vgradient(s, 0, 0, s->w, s->h - TASKBAR_H, theme_color(2), theme_color(3));
    gfx_text(s, s->w - 8 * 6 - 20, s->h - TASKBAR_H - 28, "MiniOS", rgb(200, 210, 230));
    for (int i = 0; i < app_count(); i++) {
        const struct app *a = app_get(i);
        int x, y;
        cell(i, &x, &y);
        if (i == selected)
            gfx_fill(s, x + 4, y, CELL_W - 8, CELL_H - 6, rgb(90, 130, 190));
        const uint32_t *px = icon_find(a->icon);
        if (px)
            gfx_icon(s, x + (CELL_W - ICON_SIZE) / 2, y + 6, px, ICON_SIZE);
        int tw = 8 * (int)strlen(a->name);
        int tx = x + (CELL_W - tw) / 2;
        gfx_text(s, tx + 1, y + 45, a->name, rgb(10, 15, 25));
        gfx_text(s, tx, y + 44, a->name, rgb(255, 255, 255));
    }
    painted_theme = settings.theme;
}

void desktop_draw(struct surface *back) {
    if (painted_theme != settings.theme)
        desktop_redraw();
    memcpy(back->px, wallpaper.px, (uint64_t)back->w * (back->h - TASKBAR_H) * 4);
}

int desktop_click(int x, int y) {
    int hit = -1;
    for (int i = 0; i < app_count(); i++) {
        int cx, cy;
        cell(i, &cx, &cy);
        if (x >= cx && x < cx + CELL_W && y >= cy && y < cy + CELL_H)
            hit = i;
    }
    uint64_t now = uptime_ms();
    int launch = hit >= 0 && hit == selected && now - last_click < 600;
    selected = hit;
    last_click = now;
    desktop_redraw();
    if (launch) {
        selected = -1;
        desktop_redraw();
        app_launch(hit);
    }
    return hit >= 0;
}
