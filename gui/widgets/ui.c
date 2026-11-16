#include <gui/ui.h>
#include <gui/settings.h>
#include <lib/string.h>
#include <lib/printf.h>

static const uint32_t palettes[MODES][UC_COUNT] = {
    { 0x101630, 0x0C1126, 0x18203E, 0x2A355E, 0xE6ECFF, 0x8C98BE, 0x26304F, 0x3A4466,
      0x0E142C, 0xF0F4FF, 0x96A5D2, 0x6E8CE6, 0x222E5C, 0x161E40, 0xECF1FF },
    { 0xF3F5FA, 0xE6EAF3, 0xFFFFFF, 0xC9D1E3, 0x1B2236, 0x5F6B86, 0xD5DCEB, 0xA8B2C8,
      0xF4F6FC, 0x1B2236, 0x55617C, 0x8CA0D2, 0xFDFDFF, 0xE8ECF5, 0x1B2236 },
    { 0x000000, 0x000000, 0x0C0C0C, 0xFFFFFF, 0xFFFFFF, 0xFFE14D, 0x3C3C3C, 0x8A8A8A,
      0x000000, 0xFFFFFF, 0xFFE14D, 0xFFFFFF, 0x000000, 0x000000, 0xFFFFFF },
};

uint32_t ui_color(int which) {
    int m = settings.mode >= 0 && settings.mode < MODES ? settings.mode : 0;
    return which >= 0 && which < UC_COUNT ? palettes[m][which] : 0;
}

int ui_light(void) {
    return settings.mode == MODE_LIGHT;
}

uint32_t ui_accent(void) {
    return settings.mode == MODE_CONTRAST ? 0x0A64F0 : theme_color(0);
}

void ui_glass(struct surface *s, int x, int y, int w, int h, int r, int alpha) {
    if (settings.mode == MODE_CONTRAST)
        alpha = 255;
    gfx_round(s, x, y, w, h, r, UI_GLASS, alpha);
    gfx_round_frame(s, x, y, w, h, r, UI_GLASS_EDGE, settings.mode == MODE_CONTRAST ? 255 : 120);
}

void ui_section(struct surface *s, int x, int y, int w, const char *title) {
    ui_title(s, x, y, title);
    gfx_fill(s, x, y + 22, w, 1, UI_LINE);
}

void ui_checkbox(struct surface *s, int x, int y, int on) {
    gfx_round(s, x, y, 18, 18, 4, on ? ui_accent() : UI_SIDE, 255);
    gfx_round_frame(s, x, y, 18, 18, 4, on ? ui_accent() : UI_LINE, 255);
    if (on)
        ui_check(s, x + 9, y + 9, 6, ui_accent());
}

void ui_radio(struct surface *s, int x, int y, const char *label, int on, int enabled) {
    gfx_circle(s, x + 8, y + 8, 8, enabled ? UI_TEXT : UI_MUTED);
    gfx_circle(s, x + 8, y + 8, 6, UI_BG);
    if (on)
        gfx_circle(s, x + 8, y + 8, 4, ui_accent());
    gfx_text(s, x + 26, y, label, enabled ? UI_TEXT : UI_MUTED);
}

void ui_field(struct surface *s, int x, int y, int w, const char *text, const char *hint, int focused) {
    gfx_round(s, x, y, w, 30, 8, UI_SIDE, 255);
    gfx_round_frame(s, x, y, w, 30, 8, focused ? ui_accent() : UI_LINE, 255);
    if (text && text[0])
        ui_text_fit(s, x + 10, y + 7, w - 24, text, UI_TEXT);
    else if (hint)
        ui_text_fit(s, x + 10, y + 7, w - 24, hint, UI_DIM);
    if (focused) {
        int cw = text ? gfx_text_width(text) : 0;
        gfx_fill(s, x + 10 + (cw < w - 24 ? cw : w - 24), y + 6, 2, 18, ui_accent());
    }
}

void ui_shield(struct surface *s, int cx, int cy, int size, uint32_t c) {
    int half = size / 2;
    gfx_round(s, cx - half, cy - size * 46 / 80, size, size * 60 / 80, size / 7, c, 255);
    ui_triangle(s, cx - half, cy + size * 6 / 80, cx + half, cy + size * 6 / 80, cx, cy + size * 52 / 80, c);
}

void ui_disk(struct surface *s, int x, int y, uint32_t c) {
    gfx_round(s, x, y, 40, 40, 8, c, 255);
    gfx_round(s, x + 6, y + 12, 28, 16, 3, 0xDCE4F8, 255);
    gfx_fill(s, x + 10, y + 19, 12, 2, 0x5A6488);
    gfx_circle(s, x + 29, y + 20, 2, UI_GOOD);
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
    gfx_round(s, x, y, 40, 22, 11, on ? ui_accent() : UI_MUTED, 255);
    gfx_circle(s, on ? x + 29 : x + 11, y + 11, 8, 0xFFFFFF);
}

void ui_progress(struct surface *s, int x, int y, int w, int h, int percent) {
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    gfx_round(s, x, y, w, h, h / 2, UI_TRACK, 255);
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
            uint32_t c = angle_of(dx, dy) < limit ? color : UI_TRACK;
            gfx_fill(s, cx + dx, cy + dy, 1, 1, c);
        }
}

void ui_gauge(struct surface *s, int cx, int cy, int r, int percent, uint32_t color, const char *label) {
    ui_ring(s, cx, cy, r, percent, color);
    char text[8];
    ksnprintf(text, sizeof text, "%d%%", percent < 0 ? 0 : percent > 100 ? 100 : percent);
    ui_title(s, cx - gfx_text_width(text) / 2, cy - 8, text);
    if (label)
        gfx_text(s, cx - gfx_text_width(label) / 2, cy + r + 8, label, UI_DIM);
}

void ui_refresh_icon(struct surface *s, int cx, int cy, int r, uint32_t c) {
    int t = r / 5 > 2 ? r / 5 : 2, k = r * 11 / 34;
    ui_arc(s, cx, cy, r, t, 30, 170, c);
    ui_arc(s, cx, cy, r, t, 210, 350, c);
    ui_triangle(s, cx - k * 8 / 11, cy + r - 3, cx + k * 6 / 11, cy + r - k, cx + k * 6 / 11, cy + r + k * 8 / 11, c);
    ui_triangle(s, cx + k * 8 / 11, cy - r + 3, cx - k * 6 / 11, cy - r - k * 8 / 11, cx - k * 6 / 11, cy - r + k, c);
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
    gfx_text_bold(s, x, y, text, UI_TEXT);
}

static int fit_length(const char *text, int max_w, int *dots) {
    int n = (int)strlen(text);
    *dots = 0;
    if (gfx_text_width(text) <= max_w)
        return n;
    int limit = max_w - gfx_text_width("..");
    char buf[128];
    int k = 0, w = 0;
    while (k < n && k < (int)sizeof buf - 1) {
        buf[k] = text[k];
        buf[k + 1] = 0;
        int nw = gfx_text_width(buf);
        if (nw > limit)
            break;
        w = nw;
        k++;
    }
    (void)w;
    *dots = 1;
    return k;
}

void ui_text_fit(struct surface *s, int x, int y, int max_w, const char *text, uint32_t c) {
    if (max_w <= 0)
        return;
    int dots;
    int k = fit_length(text, max_w, &dots);
    if (!dots) {
        gfx_text(s, x, y, text, c);
        return;
    }
    char buf[132];
    if (k > 127)
        k = 127;
    memcpy(buf, text, k);
    buf[k] = '.';
    buf[k + 1] = '.';
    buf[k + 2] = 0;
    gfx_text(s, x, y, buf, c);
}

void ui_text_wrap(struct surface *s, int x, int y, int max_w, const char *text, uint32_t c, int lines) {
    for (int line = 0; line < lines && *text; line++) {
        if (gfx_text_width(text) <= max_w || line == lines - 1) {
            ui_text_fit(s, x, y + line * 18, max_w, text, c);
            return;
        }
        char buf[128];
        int n = (int)strlen(text), cut = 0;
        for (int k = 1; k <= n && k < (int)sizeof buf; k++) {
            if (text[k] != ' ' && text[k] != 0)
                continue;
            memcpy(buf, text, k);
            buf[k] = 0;
            if (gfx_text_width(buf) > max_w)
                break;
            cut = k;
        }
        if (!cut) {
            int dots;
            cut = fit_length(text, max_w, &dots);
            if (!cut)
                cut = 1;
        }
        memcpy(buf, text, cut);
        buf[cut] = 0;
        gfx_text(s, x, y + line * 18, buf, c);
        text += cut;
        while (*text == ' ')
            text++;
    }
}

int ui_hit(int px, int py, int x, int y, int w, int h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}
