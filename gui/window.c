#include <gui/window_manager.h>
#include <gui/settings.h>
#include <gui/ui.h>
#include <mm/heap.h>
#include <lib/string.h>

#define BUTTON_STEP 24

static void cross(struct surface *s, int cx, int cy, uint32_t c) {
    for (int i = -3; i <= 3; i++) {
        gfx_fill(s, cx + i, cy + i, 1, 1, c);
        gfx_fill(s, cx + i, cy - i, 1, 1, c);
    }
}

static int has_max(struct window *w) {
    return w->resizable;
}

static int button_x(struct window *w, int index) {
    return w->x + w->w - 16 - index * BUTTON_STEP;
}

static int min_index(struct window *w) {
    return has_max(w) ? 2 : 1;
}

void window_draw(struct window *w, struct surface *back, int focused) {
    gfx_noclip(back);
    int full = w->h + TITLE_H;
    if (!w->maximized) {
        gfx_round(back, w->x - 3, w->y + 1, w->w + 10, full + 9, 12, rgb(0, 0, 0), 35);
        gfx_round(back, w->x + 1, w->y + 4, w->w + 3, full + 3, 8, rgb(0, 0, 0), 55);
    }
    uint32_t top = ui_color(UC_TITLE_TOP), bottom = ui_color(UC_TITLE_BOTTOM);
    if (!focused) {
        top = gfx_mix(top, ui_color(UC_MUTED), 70);
        bottom = gfx_mix(bottom, ui_color(UC_MUTED), 70);
    }
    int radius = w->maximized ? 0 : 10;
    gfx_round(back, w->x, w->y, w->w, TITLE_H + 12, radius, top, 255);
    gfx_vgradient(back, w->x, w->y + 8, w->w, TITLE_H - 8, gfx_mix(top, bottom, 100), bottom);
    if (focused)
        gfx_blend(back, w->x + 10, w->y, w->w - 20, 1, theme_color(0), 220);
    int buttons = has_max(w) ? 3 : 2;
    gfx_clip(back, w->x, w->y, w->w - 12 - buttons * BUTTON_STEP, TITLE_H);
    uint32_t title = ui_color(UC_TITLE_TEXT);
    gfx_text(back, w->x + 12, w->y + (TITLE_H - 16) / 2, w->title, focused ? title : gfx_mix(title, top, 110));
    gfx_noclip(back);
    int cy = w->y + TITLE_H / 2;
    uint32_t idle = rgb(110, 118, 140);
    int close_x = button_x(w, 0);
    gfx_circle(back, close_x, cy, 7, focused ? rgb(236, 84, 96) : idle);
    cross(back, close_x, cy, rgb(255, 255, 255));
    if (has_max(w)) {
        int max_x = button_x(w, 1);
        gfx_circle(back, max_x, cy, 7, focused ? rgb(72, 190, 110) : idle);
        if (w->maximized) {
            gfx_frame(back, max_x - 2, cy - 4, 6, 6, rgb(255, 255, 255));
            gfx_frame(back, max_x - 4, cy - 2, 6, 6, rgb(255, 255, 255));
        } else {
            gfx_frame(back, max_x - 3, cy - 3, 7, 7, rgb(255, 255, 255));
        }
    }
    int min_x = button_x(w, min_index(w));
    gfx_circle(back, min_x, cy, 7, focused ? rgb(240, 180, 60) : idle);
    gfx_fill(back, min_x - 3, cy, 7, 2, rgb(255, 255, 255));
    gfx_fill(back, w->x, w->y + TITLE_H, w->w, w->h, w->content ? rgb(245, 245, 245) : UI_BG);
    gfx_clip(back, w->x, w->y + TITLE_H, w->w, w->h);
    if (w->content)
        gfx_blit(back, w->x, w->y + TITLE_H, w->content, w->cw, w->ch);
    else if (w->draw)
        w->draw(w, back, w->x, w->y + TITLE_H);
    gfx_noclip(back);
    if (w->resizable && !w->maximized) {
        int rx = w->x + w->w - 4, ry = w->y + TITLE_H + w->h - 4;
        for (int a = 0; a < 3; a++)
            for (int b = 0; a + b < 3; b++)
                gfx_fill(back, rx - 4 * a - 2, ry - 4 * b - 2, 2, 2, rgb(130, 140, 160));
    }
    if (w->maximized)
        return;
    uint32_t edge = focused ? theme_color(0) : ui_color(UC_LINE);
    int a = focused ? 200 : 160;
    gfx_clip(back, w->x - 1, w->y - 1, w->w + 2, TITLE_H);
    gfx_round_frame(back, w->x - 1, w->y - 1, w->w + 2, full + 2, 10, edge, a);
    gfx_noclip(back);
    gfx_blend(back, w->x - 1, w->y + TITLE_H - 1, 1, w->h + 2, edge, a);
    gfx_blend(back, w->x + w->w, w->y + TITLE_H - 1, 1, w->h + 2, edge, a);
    gfx_blend(back, w->x, w->y + full, w->w, 1, edge, a);
}

static int hit_button(struct window *w, int x, int y, int index) {
    int lx = x - button_x(w, index), ly = y - w->y;
    return ly >= 0 && ly < TITLE_H && lx >= -10 && lx < 10;
}

int window_hit_close(struct window *w, int x, int y) {
    return hit_button(w, x, y, 0);
}

int window_hit_max(struct window *w, int x, int y) {
    return has_max(w) && hit_button(w, x, y, 1);
}

int window_hit_min(struct window *w, int x, int y) {
    return hit_button(w, x, y, min_index(w));
}

int window_hit_grip(struct window *w, int x, int y) {
    int lx = x - w->x, ly = y - w->y;
    return w->resizable && !w->maximized && lx >= w->w - 14 && lx < w->w && ly >= TITLE_H + w->h - 14
        && ly < TITLE_H + w->h;
}

int window_hit_title(struct window *w, int x, int y) {
    int lx = x - w->x, ly = y - w->y;
    return ly >= 0 && ly < TITLE_H && lx >= 0 && lx < w->w;
}

void window_push_event(struct window *w, const struct gui_event *ev) {
    if (!w->owner)
        return;
    if (w->ev_count == WIN_EVENTS) {
        w->ev_head = (w->ev_head + 1) % WIN_EVENTS;
        w->ev_count--;
    }
    w->events[(w->ev_head + w->ev_count) % WIN_EVENTS] = *ev;
    w->ev_count++;
}

int window_set_size(struct window *w, int width, int height) {
    if (!w->content) {
        w->w = width;
        w->h = height;
        return 0;
    }
    uint32_t *px = kmalloc((uint64_t)width * height * 4);
    if (!px)
        return -1;
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
            px[y * width + x] = x < w->cw && y < w->ch ? w->content[y * w->cw + x] : rgb(245, 245, 245);
    kfree(w->content);
    w->content = px;
    w->cw = w->w = width;
    w->ch = w->h = height;
    return 0;
}
