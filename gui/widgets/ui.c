#include <gui/ui.h>
#include <gui/settings.h>
#include <lib/string.h>

uint32_t ui_accent(void) {
    return theme_color(0);
}

void ui_background(struct surface *s, int x, int y, int w, int h) {
    gfx_fill(s, x, y, w, h, UI_BG);
}

void ui_card(struct surface *s, int x, int y, int w, int h) {
    gfx_round(s, x, y, w, h, 10, UI_CARD, 255);
    gfx_round_frame(s, x, y, w, h, 10, UI_LINE, 255);
}

void ui_sidebar(struct surface *s, int x, int y, int w, int h) {
    gfx_fill(s, x, y, w, h, UI_SIDE);
    gfx_fill(s, x + w - 1, y, 1, h, UI_LINE);
}

void ui_side_item(struct surface *s, int x, int y, int w, const char *label, uint32_t dot, int active) {
    if (active)
        gfx_round(s, x + 6, y, w - 12, 26, 8, ui_accent(), 190);
    gfx_round(s, x + 14, y + 8, 10, 10, 3, dot, 255);
    ui_text_fit(s, x + 32, y + 5, w - 40, label, active ? 0xFFFFFF : UI_TEXT);
}

void ui_button(struct surface *s, int x, int y, int w, int h, const char *label, int primary) {
    gfx_round(s, x, y, w, h, 8, primary ? ui_accent() : UI_CARD, 255);
    if (!primary)
        gfx_round_frame(s, x, y, w, h, 8, UI_LINE, 255);
    int tw = gfx_text_width(label);
    gfx_text(s, x + (w - tw) / 2, y + (h - 16) / 2, label, primary ? 0xFFFFFF : UI_TEXT);
}

void ui_toggle(struct surface *s, int x, int y, int on) {
    gfx_round(s, x, y, 40, 22, 11, on ? ui_accent() : 0x3A4466, 255);
    gfx_circle(s, on ? x + 29 : x + 11, y + 11, 8, 0xFFFFFF);
}

void ui_progress(struct surface *s, int x, int y, int w, int h, int percent) {
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    gfx_round(s, x, y, w, h, h / 2, 0x26304F, 255);
    int fw = w * percent / 100;
    if (fw >= h)
        gfx_round(s, x, y, fw, h, h / 2, ui_accent(), 255);
}

static int isqrt(int v) {
    int r = 0;
    while ((r + 1) * (r + 1) <= v)
        r++;
    return r;
}

static int angle_of(int dx, int dy) {
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int a = ax + ay ? ay * 90 / (ax + ay) : 0;
    if (dx >= 0 && dy < 0)
        return 90 - a;
    if (dx >= 0)
        return 90 + a;
    if (dy >= 0)
        return 270 - a;
    return 270 + a;
}

void ui_arc(struct surface *s, int cx, int cy, int r, int thick, int from, int to, uint32_t color) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++) {
            int d = isqrt(dx * dx + dy * dy);
            int a = angle_of(dx, dy);
            if (d <= r && d > r - thick && a >= from && a <= to)
                gfx_fill(s, cx + dx, cy + dy, 1, 1, color);
        }
}

static int edge(int ax, int ay, int bx, int by, int px, int py) {
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

void ui_triangle(struct surface *s, int x0, int y0, int x1, int y1, int x2, int y2, uint32_t color) {
    int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
    int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    for (int y = miny; y <= maxy; y++)
        for (int x = minx; x <= maxx; x++) {
            int a = edge(x0, y0, x1, y1, x, y), b = edge(x1, y1, x2, y2, x, y), c = edge(x2, y2, x0, y0, x, y);
            if ((a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0))
                gfx_fill(s, x, y, 1, 1, color);
        }
}

void ui_ring(struct surface *s, int cx, int cy, int r, int percent, uint32_t color) {
    int inner = r - 7, limit = percent * 360 / 100;
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++) {
            int d = isqrt(dx * dx + dy * dy);
            if (d > r || d < inner)
                continue;
            uint32_t c = angle_of(dx, dy) < limit ? color : 0x26304F;
            gfx_fill(s, cx + dx, cy + dy, 1, 1, c);
        }
}

void ui_check(struct surface *s, int cx, int cy, int r, uint32_t color) {
    gfx_circle(s, cx, cy, r, color);
    int k = r / 3 > 1 ? r / 3 : 1;
    for (int i = 0; i <= k; i++)
        gfx_fill(s, cx - k + i - 1, cy + i - 1, 3, 3, 0xFFFFFF);
    for (int i = 0; i <= 2 * k; i++)
        gfx_fill(s, cx + i - 1, cy + k - i - 1, 3, 3, 0xFFFFFF);
}

void ui_folder(struct surface *s, int x, int y, int size) {
    int tab = size * 2 / 5, h = size * 3 / 4;
    gfx_round(s, x, y + size / 8, tab, size / 5, 3, 0x3B7FE0, 255);
    gfx_round(s, x, y + size / 4 - 2, size, h, 5, 0x4A90F0, 255);
    gfx_round(s, x, y + size / 3, size, h - size / 12, 5, 0x5AA6FF, 255);
    gfx_blend(s, x + 4, y + size / 3 + 2, size - 8, 1, 0xFFFFFF, 90);
}

void ui_file(struct surface *s, int x, int y, int size) {
    int w = size * 3 / 4, ox = x + (size - w) / 2;
    gfx_round(s, ox, y, w, size, 4, 0xDCE4F8, 255);
    gfx_fill(s, ox + w - size / 5, y, size / 5, size / 5, 0xA8B6DA);
    for (int i = 0; i < 4; i++)
        gfx_fill(s, ox + 6, y + size / 3 + i * (size / 8), w - 12, 2, 0x8C9CC4);
}

void ui_title(struct surface *s, int x, int y, const char *text) {
    gfx_text(s, x, y, text, UI_TEXT);
    gfx_text(s, x + 1, y, text, UI_TEXT);
}

void ui_text_fit(struct surface *s, int x, int y, int max_w, const char *text, uint32_t c) {
    char buf[64];
    int max = max_w / 8;
    if (max <= 0)
        return;
    if (max > (int)sizeof buf - 1)
        max = sizeof buf - 1;
    int n = (int)strlen(text);
    if (n <= max) {
        gfx_text(s, x, y, text, c);
        return;
    }
    memcpy(buf, text, max);
    if (max > 2)
        buf[max - 1] = buf[max - 2] = '.';
    buf[max] = 0;
    gfx_text(s, x, y, buf, c);
}

int ui_hit(int px, int py, int x, int y, int w, int h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}
