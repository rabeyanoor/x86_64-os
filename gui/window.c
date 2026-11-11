#include <gui/window_manager.h>
#include <gui/settings.h>
#include <mm/heap.h>
#include <lib/string.h>

void window_draw(struct window *w, struct surface *back, int focused) {
    gfx_noclip(back);
    gfx_fill(back, w->x + 4, w->y + 4, w->w, w->h + TITLE_H, rgb(10, 20, 35));
    uint32_t top = focused ? theme_color(0) : rgb(120, 130, 145);
    uint32_t bottom = focused ? theme_color(1) : rgb(90, 100, 115);
    gfx_vgradient(back, w->x, w->y, w->w, TITLE_H, top, bottom);
    gfx_clip(back, w->x, w->y, w->w - 24, TITLE_H);
    gfx_text(back, w->x + 8, w->y + 3, w->title, rgb(255, 255, 255));
    gfx_noclip(back);
    int bx = w->x + w->w - 20, by = w->y + 3;
    gfx_fill(back, bx, by, 16, 16, focused ? rgb(220, 70, 60) : rgb(150, 150, 160));
    gfx_char(back, bx + 4, by, 'x', rgb(255, 255, 255));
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
    gfx_frame(back, w->x - 1, w->y - 1, w->w + 2, w->h + TITLE_H + 2, rgb(20, 30, 50));
}

int window_hit_close(struct window *w, int x, int y) {
    int lx = x - w->x, ly = y - w->y;
    return ly >= 0 && ly < TITLE_H && lx >= w->w - 20 && lx < w->w - 4;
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
