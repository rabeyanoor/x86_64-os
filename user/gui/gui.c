#include "gui.h"

extern const uint8_t font8x16[95][16];

int gui_window(const char *title, int w, int h, struct canvas *c) {
    c->px = malloc((size_t)w * h * 4);
    if (!c->px)
        return -1;
    c->w = w;
    c->h = h;
    int64_t r = syscall6(SYS_WIN_CREATE, (uint64_t)title, w, h, 0, 0);
    if (r < 0) {
        errno = (int)-r;
        return -1;
    }
    return (int)r;
}

int gui_present(int win, struct canvas *c) {
    return (int)syscall6(SYS_WIN_UPDATE, win, (uint64_t)c->px, c->w, c->h, 0);
}

int gui_event(int win, struct gui_event *ev, int timeout_ms) {
    return (int)syscall6(SYS_WIN_EVENT, win, (uint64_t)ev, timeout_ms, 0, 0);
}

int gui_notify(const char *text) {
    return (int)syscall6(SYS_NOTIFY, (uint64_t)text, 0, 0, 0, 0);
}

int gui_resize(struct canvas *c, int w, int h) {
    uint32_t *px = malloc((size_t)w * h * 4);
    if (!px)
        return -1;
    free(c->px);
    c->px = px;
    c->w = w;
    c->h = h;
    return 0;
}

void gui_fill(struct canvas *c, int x, int y, int w, int h, uint32_t color) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > c->w ? c->w : x + w, y1 = y + h > c->h ? c->h : y + h;
    for (int py = y0; py < y1; py++)
        for (int px = x0; px < x1; px++)
            c->px[py * c->w + px] = color;
}

void gui_frame(struct canvas *c, int x, int y, int w, int h, uint32_t color) {
    gui_fill(c, x, y, w, 1, color);
    gui_fill(c, x, y + h - 1, w, 1, color);
    gui_fill(c, x, y, 1, h, color);
    gui_fill(c, x + w - 1, y, 1, h, color);
}

void gui_char(struct canvas *c, int x, int y, char ch, uint32_t color) {
    if (ch < 32 || ch > 126)
        ch = '?';
    const uint8_t *g = font8x16[ch - 32];
    for (int row = 0; row < 16; row++) {
        int py = y + row;
        if (py < 0 || py >= c->h)
            continue;
        for (int col = 0; col < 8; col++) {
            int px = x + col;
            if (px >= 0 && px < c->w && (g[row] & (0x80 >> col)))
                c->px[py * c->w + px] = color;
        }
    }
}

void gui_text(struct canvas *c, int x, int y, const char *s, uint32_t color) {
    for (; *s; s++, x += 8)
        gui_char(c, x, y, *s, color);
}

void gui_button(struct canvas *c, int x, int y, int w, int h, const char *label, uint32_t bg) {
    gui_fill(c, x, y, w, h, bg);
    gui_frame(c, x, y, w, h, RGB(150, 160, 175));
    int tw = 8 * (int)strlen(label);
    gui_text(c, x + (w - tw) / 2, y + (h - 16) / 2, label, RGB(20, 25, 35));
}

void gui_bar(struct canvas *c, int x, int y, int w, int h, uint64_t value, uint64_t max, uint32_t color) {
    gui_fill(c, x, y, w, h, RGB(215, 220, 230));
    int filled = max ? (int)(value * (uint64_t)w / max) : 0;
    gui_fill(c, x, y, filled > w ? w : filled, h, color);
    gui_frame(c, x, y, w, h, RGB(150, 160, 175));
}

void gui_graph(struct canvas *c, int x, int y, int w, int h, const uint8_t *samples, int count, uint32_t color) {
    gui_fill(c, x, y, w, h, RGB(20, 26, 36));
    for (int g = 1; g < 4; g++)
        gui_fill(c, x, y + g * h / 4, w, 1, RGB(45, 55, 70));
    int step = count > 1 ? w / count : w;
    if (step < 1)
        step = 1;
    for (int i = 0; i < count; i++) {
        int bh = samples[i] * (h - 2) / 100;
        gui_fill(c, x + i * step, y + h - 1 - bh, step > 1 ? step - 1 : 1, bh, color);
    }
    gui_frame(c, x, y, w, h, RGB(90, 100, 120));
}

int gui_inside(int px, int py, int x, int y, int w, int h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}
