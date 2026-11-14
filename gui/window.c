#include <gui/window_manager.h>
#include <gui/settings.h>
#include <mm/heap.h>
#include <lib/string.h>

static void cross(struct surface *s, int cx, int cy, uint32_t c) {
    for (int i = -3; i <= 3; i++) {
        gfx_fill(s, cx + i, cy + i, 1, 1, c);
        gfx_fill(s, cx + i, cy - i, 1, 1, c);
    }
}

void window_draw(struct window *w, struct surface *back, int focused) {
    gfx_noclip(back);
    int full = w->h + TITLE_H;
    gfx_round(back, w->x - 3, w->y + 1, w->w + 10, full + 9, 12, rgb(0, 0, 0), 35);
    gfx_round(back, w->x + 1, w->y + 4, w->w + 3, full + 3, 8, rgb(0, 0, 0), 55);
    uint32_t top = focused ? rgb(34, 46, 92) : rgb(38, 42, 58);
    uint32_t bottom = focused ? rgb(22, 30, 64) : rgb(30, 33, 46);
    gfx_round(back, w->x, w->y, w->w, TITLE_H + 12, 10, top, 255);
    gfx_vgradient(back, w->x, w->y + 8, w->w, TITLE_H - 8, gfx_mix(top, bottom, 100), bottom);
    if (focused)
        gfx_blend(back, w->x + 10, w->y, w->w - 20, 1, theme_color(0), 220);
    gfx_clip(back, w->x, w->y, w->w - 56, TITLE_H);
    gfx_text(back, w->x + 12, w->y + (TITLE_H - 16) / 2, w->title,
             focused ? rgb(236, 241, 255) : rgb(150, 158, 178));
    gfx_noclip(back);
    int cy = w->y + TITLE_H / 2;
    int close_x = w->x + w->w - 16, min_x = w->x + w->w - 40;
    gfx_circle(back, close_x, cy, 7, focused ? rgb(236, 84, 96) : rgb(90, 96, 116));
    cross(back, close_x, cy, rgb(255, 255, 255));
    gfx_circle(back, min_x, cy, 7, focused ? rgb(240, 180, 60) : rgb(90, 96, 116));
    gfx_fill(back, min_x - 3, cy, 7, 2, rgb(255, 255, 255));
    gfx_fill(back, w->x, w->y + TITLE_H, w->w, w->h, rgb(245, 245, 245));
    gfx_clip(back, w->x, w->y + TITLE_H, w->w, w->h);
    if (w->content)
        gfx_blit(back, w->x, w->y + TITLE_H, w->content, w->cw, w->ch);
    else if (w->draw)
        w->draw(w, back, w->x, w->y + TITLE_H);
    gfx_noclip(back);
    if (w->resizable) {
        int rx = w->x + w->w - 4, ry = w->y + TITLE_H + w->h - 4;
        for (int a = 0; a < 3; a++)
            for (int b = 0; a + b < 3; b++)
                gfx_fill(back, rx - 4 * a - 2, ry - 4 * b - 2, 2, 2, rgb(130, 140, 160));
    }
    uint32_t edge = focused ? theme_color(0) : rgb(60, 70, 100);
    int a = focused ? 200 : 160;
    gfx_clip(back, w->x - 1, w->y - 1, w->w + 2, TITLE_H);
    gfx_round_frame(back, w->x - 1, w->y - 1, w->w + 2, full + 2, 10, edge, a);
    gfx_noclip(back);
    gfx_blend(back, w->x - 1, w->y + TITLE_H - 1, 1, w->h + 2, edge, a);
    gfx_blend(back, w->x + w->w, w->y + TITLE_H - 1, 1, w->h + 2, edge, a);
    gfx_blend(back, w->x, w->y + full, w->w, 1, edge, a);
}

int window_hit_close(struct window *w, int x, int y) {
    int lx = x - w->x, ly = y - w->y;
    return ly >= 0 && ly < TITLE_H && lx >= w->w - 26 && lx < w->w - 6;
}

int window_hit_min(struct window *w, int x, int y) {
    int lx = x - w->x, ly = y - w->y;
    return ly >= 0 && ly < TITLE_H && lx >= w->w - 50 && lx < w->w - 30;
}

int window_hit_grip(struct window *w, int x, int y) {
    int lx = x - w->x, ly = y - w->y;
    return w->resizable && lx >= w->w - 14 && lx < w->w && ly >= TITLE_H + w->h - 14 && ly < TITLE_H + w->h;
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
