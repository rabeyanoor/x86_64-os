#include <gui/graphics.h>
#include <gui/font.h>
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
    const uint8_t *g = font8x16[c - 32];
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

void gfx_text(struct surface *s, int x, int y, const char *str, uint32_t fg) {
    for (; *str; str++, x += 8)
        gfx_char(s, x, y, *str, fg);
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
