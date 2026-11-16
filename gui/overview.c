#include <gui/overview.h>
#include <gui/window_manager.h>
#include <gui/desktop.h>
#include <gui/settings.h>
#include <gui/ui.h>
#include <lib/printf.h>
#include <lib/string.h>

#define GAP     36
#define TILE_W  260
#define BUTTON_W 260
#define BUTTON_H 36

static const char *const names[DESKTOPS] = { "Work", "Personal", "Development", "Media" };

struct layout {
    int x0, y0, tw, th;
};

static void layout(struct surface *s, struct layout *l) {
    l->tw = (s->w - (DESKTOPS + 1) * GAP) / DESKTOPS;
    if (l->tw > TILE_W)
        l->tw = TILE_W;
    l->th = l->tw * s->h / s->w;
    l->x0 = (s->w - DESKTOPS * l->tw - (DESKTOPS - 1) * GAP) / 2;
    l->y0 = TOPBAR_H + 110;
}

static int tile_x(const struct layout *l, int d) {
    return l->x0 + d * (l->tw + GAP);
}

static int button_y(const struct layout *l) {
    return l->y0 + l->th + 70;
}

static void thumb_wallpaper(struct surface *s, int x, int y, int tw, int th) {
    const struct surface *wp = desktop_wallpaper();
    if (!wp->px)
        return;
    for (int ty = 0; ty < th; ty++) {
        int py = y + ty;
        if (py < 0 || py >= s->h)
            continue;
        const uint32_t *src = wp->px + (uint64_t)(ty * wp->h / th) * wp->w;
        uint32_t *dst = s->px + (uint64_t)py * s->w;
        for (int tx = 0; tx < tw; tx++) {
            int px = x + tx;
            if (px >= 0 && px < s->w)
                dst[px] = src[tx * wp->w / tw];
        }
    }
}

static void thumb_window(struct surface *s, struct window *w, int x, int y, int tw, int th) {
    int sw = wm_screen_w(), sh = wm_screen_h();
    int wx = x + w->x * tw / sw, wy = y + w->y * th / sh;
    int ww = w->w * tw / sw, wh = (w->h + TITLE_H) * th / sh;
    if (ww < 12)
        ww = 12;
    if (wh < 10)
        wh = 10;
    int bar = TITLE_H * th / sh;
    if (bar < 4)
        bar = 4;
    gfx_clip(s, x, y, tw, th);
    gfx_round(s, wx + 1, wy + 2, ww, wh, 3, 0, 80);
    gfx_fill(s, wx, wy, ww, bar, ui_color(UC_TITLE_TOP));
    if (w->content) {
        int body = wh - bar;
        for (int ty = 0; ty < body; ty++)
            for (int tx = 0; tx < ww; tx++) {
                int cx = tx * w->cw / ww, cy = ty * w->ch / body;
                gfx_fill(s, wx + tx, wy + bar + ty, 1, 1, w->content[cy * w->cw + cx]);
            }
    } else {
        gfx_fill(s, wx, wy + bar, ww, wh - bar, UI_BG);
        gfx_fill(s, wx + 4, wy + bar + 4, ww / 3, wh - bar - 8, UI_SIDE);
        gfx_fill(s, wx + ww / 3 + 8, wy + bar + 6, ww * 2 / 3 - 14, 2, UI_LINE);
    }
    gfx_frame(s, wx, wy, ww, wh, theme_color(0));
    gfx_clip(s, wx + 3, wy + bar, ww - 6, wh - bar);
    if (wh - bar > 20)
        gfx_text(s, wx + 4, wy + bar + (wh - bar) / 2 - 8, w->title, UI_TEXT);
    gfx_noclip(s);
}

void overview_draw(struct surface *s, int mx, int my) {
    gfx_blend(s, 0, 0, s->w, s->h, ui_light() ? rgb(230, 236, 248) : rgb(4, 8, 22), 170);
    struct layout l;
    layout(s, &l);
    const char *head = "Workspaces";
    gfx_text_shadow(s, (s->w - gfx_text_width(head)) / 2, l.y0 - 70, head, rgb(240, 244, 255));
    const char *hint = "Click a workspace to switch. Drag a window onto 1-4 in the top bar to move it.";
    gfx_text_shadow(s, (s->w - gfx_text_width(hint)) / 2, l.y0 - 46, hint, rgb(190, 200, 230));
    for (int d = 0; d < DESKTOPS; d++) {
        int x = tile_x(&l, d), y = l.y0;
        int hot = ui_hit(mx, my, x, y, l.tw, l.th), cur = d == wm_desktop();
        if (cur || hot)
            gfx_round(s, x - 6, y - 6, l.tw + 12, l.th + 12, 12, theme_color(0), cur ? 230 : 120);
        thumb_wallpaper(s, x, y, l.tw, l.th);
        int count = 0;
        for (int i = 0; i < wm_window_count(); i++) {
            struct window *w = wm_window(i);
            if (w->visible && w->desktop == d)
                count++;
        }
        for (int i = 0; i < wm_window_count(); i++) {
            struct window *w = wm_window(i);
            if (w->visible && w->desktop == d)
                thumb_window(s, w, x, y, l.tw, l.th);
        }
        char label[48];
        ksnprintf(label, sizeof label, "%d  %s", d + 1, names[d]);
        gfx_text_shadow(s, x + (l.tw - gfx_text_width(label)) / 2, y + l.th + 14, label, rgb(240, 244, 255));
        ksnprintf(label, sizeof label, count == 1 ? "%d window" : "%d windows", count);
        gfx_text_shadow(s, x + (l.tw - gfx_text_width(label)) / 2, y + l.th + 32, label, rgb(170, 182, 220));
    }
    int bx = (s->w - BUTTON_W) / 2, by = button_y(&l);
    int hot = ui_hit(mx, my, bx, by, BUTTON_W, BUTTON_H);
    gfx_round(s, bx, by, BUTTON_W, BUTTON_H, 10, theme_color(0), hot ? 255 : 200);
    const char *label = "Arrange Windows (F10)";
    gfx_text(s, bx + (BUTTON_W - gfx_text_width(label)) / 2, by + 10, label, rgb(255, 255, 255));
    const char *keys = "F6 workspaces   F7 left half   F8 right half   F9 maximise   Esc close";
    gfx_text_shadow(s, (s->w - gfx_text_width(keys)) / 2, by + 60, keys, rgb(170, 182, 220));
}

int overview_click(struct surface *s, int x, int y) {
    struct layout l;
    layout(s, &l);
    for (int d = 0; d < DESKTOPS; d++)
        if (ui_hit(x, y, tile_x(&l, d) - 6, l.y0 - 6, l.tw + 12, l.th + 48))
            return d;
    if (ui_hit(x, y, (s->w - BUTTON_W) / 2, button_y(&l), BUTTON_W, BUTTON_H))
        return OVERVIEW_ADD_TILE;
    return OVERVIEW_OUTSIDE;
}
