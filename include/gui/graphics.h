#pragma once

#include <stdint.h>

struct surface {
    uint32_t *px;
    int w, h;
    int cx0, cy0, cx1, cy1;
};

static inline uint32_t rgb(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

void gfx_clip(struct surface *s, int x, int y, int w, int h);
void gfx_noclip(struct surface *s);
void gfx_fill(struct surface *s, int x, int y, int w, int h, uint32_t c);
void gfx_frame(struct surface *s, int x, int y, int w, int h, uint32_t c);
void gfx_char(struct surface *s, int x, int y, char ch, uint32_t fg);
void gfx_text(struct surface *s, int x, int y, const char *str, uint32_t fg);
void gfx_vgradient(struct surface *s, int x, int y, int w, int h, uint32_t top, uint32_t bottom);
void gfx_blit(struct surface *s, int x, int y, const uint32_t *px, int w, int h);
void gfx_icon(struct surface *s, int x, int y, const uint32_t *px, int size);
