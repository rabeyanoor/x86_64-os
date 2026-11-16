#include <gui/graphics.h>
#include <gui/font.h>
#include <gui/uifont.h>
#include <lib/string.h>

void gfx_clip(struct surface *s, int x, int y, int w, int h) {
    s->cx0 = x < 0 ? 0 : x;
    s->cy0 = y < 0 ? 0 : y;
    s->cx1 = x + w > s->w ? s->w : x + w;
    s->cy1 = y + h > s->h ? s->h : y + h;
}

void gfx_noclip(struct surface *s) {
    gfx_clip(s, 0, 0, s->w, s->h);
}

void gfx_fill(struct surface *s, int x, int y, int w, int h, uint32_t c) {
    int x0 = x < s->cx0 ? s->cx0 : x, y0 = y < s->cy0 ? s->cy0 : y;
    int x1 = x + w > s->cx1 ? s->cx1 : x + w, y1 = y + h > s->cy1 ? s->cy1 : y + h;
    for (int py = y0; py < y1; py++) {
        uint32_t *row = s->px + py * s->w;
        for (int px = x0; px < x1; px++)
            row[px] = c;
    }
}

void gfx_frame(struct surface *s, int x, int y, int w, int h, uint32_t c) {
    gfx_fill(s, x, y, w, 1, c);
    gfx_fill(s, x, y + h - 1, w, 1, c);
    gfx_fill(s, x, y, 1, h, c);
    gfx_fill(s, x + w - 1, y, 1, h, c);
}

void gfx_char(struct surface *s, int x, int y, char ch, uint32_t fg) {
    unsigned char c = (unsigned char)ch;
    if (c < 32 || c > 126)
        c = '?';
    const uint8_t *g = font_glyph(c);
    for (int gy = 0; gy < 16; gy++) {
        int py = y + gy;
        if (py < s->cy0 || py >= s->cy1 || !g[gy])
            continue;
        uint32_t *row = s->px + py * s->w;
        for (int gx = 0; gx < 8; gx++) {
            int px = x + gx;
            if (px >= s->cx0 && px < s->cx1 && (g[gy] & (0x80 >> gx)))
                row[px] = fg;
        }
    }
}

static void glyph(struct surface *s, int x, int y, const struct ui_font *f, const struct ui_glyph *g, uint32_t fg) {
    const uint8_t *a = f->px + g->offset;
    for (int gy = 0; gy < g->h; gy++) {
        int py = y + g->y + gy;
        if (py < s->cy0 || py >= s->cy1)
            continue;
        uint32_t *row = s->px + (uint64_t)py * s->w;
        for (int gx = 0; gx < g->w; gx++) {
            int px = x + g->x + gx;
            uint8_t v = a[gy * g->w + gx];
            if (!v || px < s->cx0 || px >= s->cx1)
                continue;
            row[px] = v == 255 ? fg : gfx_mix(row[px], fg, v);
        }
    }
}

static const struct ui_glyph *lookup(const struct ui_font *f, char ch) {
    unsigned char c = (unsigned char)ch;
    return &f->glyphs[c < 32 || c > 126 ? '?' - 32 : c - 32];
}

static int draw_font(struct surface *s, int x, int y, const char *str, uint32_t fg, const struct ui_font *f) {
    for (; *str; str++) {
        const struct ui_glyph *g = lookup(f, *str);
        if (g->w)
            glyph(s, x, y, f, g, fg);
        x += g->advance;
    }
    return x;
}

static int font_width(const char *str, const struct ui_font *f) {
    int w = 0;
    for (; *str; str++)
        w += lookup(f, *str)->advance;
    return w;
}

void gfx_text(struct surface *s, int x, int y, const char *str, uint32_t fg) {
    draw_font(s, x, y + 1, str, fg, &uifont_regular);
}

int gfx_text_width(const char *str) {
    return font_width(str, &uifont_regular);
}

void gfx_text_bold(struct surface *s, int x, int y, const char *str, uint32_t fg) {
    draw_font(s, x, y + 1, str, fg, &uifont_bold);
}

int gfx_text_bold_width(const char *str) {
    return font_width(str, &uifont_bold);
}

void gfx_text_big(struct surface *s, int x, int y, const char *str, uint32_t fg, int scale) {
    if (scale >= 2)
        draw_font(s, x, y, str, fg, &uifont_large);
    else
        gfx_text(s, x, y, str, fg);
}

int gfx_text_big_width(const char *str, int scale) {
    return scale >= 2 ? font_width(str, &uifont_large) : gfx_text_width(str);
}

void gfx_mono(struct surface *s, int x, int y, const char *str, uint32_t fg) {
    for (; *str; str++, x += 8)
        gfx_char(s, x, y, *str, fg);
}

int gfx_mono_width(const char *str) {
    return (int)strlen(str) * 8;
}

void gfx_vgradient(struct surface *s, int x, int y, int w, int h, uint32_t top, uint32_t bottom) {
    for (int i = 0; i < h; i++) {
        int r = ((top >> 16) & 0xFF) + (((int)((bottom >> 16) & 0xFF) - (int)((top >> 16) & 0xFF)) * i) / h;
        int g = ((top >> 8) & 0xFF) + (((int)((bottom >> 8) & 0xFF) - (int)((top >> 8) & 0xFF)) * i) / h;
        int b = (top & 0xFF) + (((int)(bottom & 0xFF) - (int)(top & 0xFF)) * i) / h;
        gfx_fill(s, x, y + i, w, 1, rgb(r, g, b));
    }
}

void gfx_blit(struct surface *s, int x, int y, const uint32_t *px, int w, int h) {
    for (int row = 0; row < h; row++) {
        int ty = y + row;
        if (ty < s->cy0 || ty >= s->cy1)
            continue;
        int x0 = x < s->cx0 ? s->cx0 : x;
        int x1 = x + w > s->cx1 ? s->cx1 : x + w;
        if (x1 > x0)
            memcpy(s->px + ty * s->w + x0, px + row * w + (x0 - x), (uint64_t)(x1 - x0) * 4);
    }
}

void gfx_icon(struct surface *s, int x, int y, const uint32_t *px, int size) {
    for (int row = 0; row < size; row++)
        for (int col = 0; col < size; col++) {
            uint32_t c = px[row * size + col];
            int tx = x + col, ty = y + row;
            if (c != 0xFF000000u && tx >= s->cx0 && tx < s->cx1 && ty >= s->cy0 && ty < s->cy1)
                s->px[ty * s->w + tx] = c;
        }
}

static uint32_t mix(uint32_t dst, uint32_t src, int a) {
    if (a <= 0)
        return dst;
    if (a >= 255)
        return src;
    uint32_t ia = 255 - (uint32_t)a;
    uint32_t rb = (src & 0xFF00FF) * (uint32_t)a + (dst & 0xFF00FF) * ia;
    uint32_t g = (src & 0x00FF00) * (uint32_t)a + (dst & 0x00FF00) * ia;
    rb = ((rb + 0x800080 + ((rb >> 8) & 0xFF00FF)) >> 8) & 0xFF00FF;
    g = ((g + 0x008000 + ((g >> 8) & 0x00FF00)) >> 8) & 0x00FF00;
    return rb | g;
}

uint32_t gfx_mix(uint32_t a, uint32_t b, int t) {
    return mix(a, b, t);
}

void gfx_blend(struct surface *s, int x, int y, int w, int h, uint32_t c, int alpha) {
    int x0 = x < s->cx0 ? s->cx0 : x, y0 = y < s->cy0 ? s->cy0 : y;
    int x1 = x + w > s->cx1 ? s->cx1 : x + w, y1 = y + h > s->cy1 ? s->cy1 : y + h;
    for (int py = y0; py < y1; py++) {
        uint32_t *row = s->px + py * s->w;
        for (int px = x0; px < x1; px++)
            row[px] = mix(row[px], c, alpha);
    }
}

static int isqrt(int v) {
    int r = 0;
    while ((r + 1) * (r + 1) <= v)
        r++;
    return r;
}

static int corner_inset(int r, int row, int h) {
    int d = row < r ? r - row : (row >= h - r ? row - (h - r - 1) : 0);
    if (d <= 0)
        return 0;
    return r - isqrt(r * r - (d - 1) * (d - 1)) + (d == r);
}

void gfx_round(struct surface *s, int x, int y, int w, int h, int r, uint32_t c, int alpha) {
    if (r * 2 > h)
        r = h / 2;
    if (r * 2 > w)
        r = w / 2;
    for (int row = 0; row < h; row++) {
        int in = corner_inset(r, row, h);
        if (alpha >= 255)
            gfx_fill(s, x + in, y + row, w - 2 * in, 1, c);
        else
            gfx_blend(s, x + in, y + row, w - 2 * in, 1, c, alpha);
    }
}

void gfx_round_frame(struct surface *s, int x, int y, int w, int h, int r, uint32_t c, int alpha) {
    if (r * 2 > h)
        r = h / 2;
    if (r * 2 > w)
        r = w / 2;
    int prev = corner_inset(r, 0, h);
    for (int row = 0; row < h; row++) {
        int in = corner_inset(r, row, h);
        int next = row + 1 < h ? corner_inset(r, row + 1, h) : in;
        if (row == 0 || row == h - 1) {
            gfx_blend(s, x + in, y + row, w - 2 * in, 1, c, alpha);
        } else {
            int span = 1 + (prev > in ? prev - in - 1 : 0) + (next > in ? next - in - 1 : 0);
            gfx_blend(s, x + in, y + row, span, 1, c, alpha);
            gfx_blend(s, x + w - in - span, y + row, span, 1, c, alpha);
        }
        prev = in;
    }
}

void gfx_circle(struct surface *s, int cx, int cy, int r, uint32_t c) {
    for (int dy = -r; dy <= r; dy++) {
        int half = isqrt(r * r - dy * dy);
        gfx_fill(s, cx - half, cy + dy, 2 * half + 1, 1, c);
    }
}

void gfx_star(struct surface *s, int cx, int cy, int r, uint32_t inner, uint32_t outer) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++) {
            int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
            int main_arm = ax * 5 + ay <= r || ay * 5 + ax <= r;
            int d1 = ax > ay ? ax - ay : ay - ax;
            int diag = d1 * 3 + (ax + ay) / 2 <= r * 2 / 3;
            if (!main_arm && !diag)
                continue;
            int px = cx + dx, py = cy + dy;
            if (px < s->cx0 || px >= s->cx1 || py < s->cy0 || py >= s->cy1)
                continue;
            int t = (ax + ay) * 255 / (r + 1);
            s->px[py * s->w + px] = mix(inner, outer, t > 255 ? 255 : t);
        }
}

void gfx_text_shadow(struct surface *s, int x, int y, const char *str, uint32_t fg) {
    gfx_text(s, x + 1, y + 1, str, rgb(5, 8, 20));
    gfx_text(s, x, y, str, fg);
}
