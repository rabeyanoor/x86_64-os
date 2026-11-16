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
void gfx_text_big(struct surface *s, int x, int y, const char *str, uint32_t fg, int scale);
int gfx_text_big_width(const char *str, int scale);
void gfx_text_bold(struct surface *s, int x, int y, const char *str, uint32_t fg);
int gfx_text_bold_width(const char *str);
void gfx_mono(struct surface *s, int x, int y, const char *str, uint32_t fg);
int gfx_mono_width(const char *str);
void gfx_vgradient(struct surface *s, int x, int y, int w, int h, uint32_t top, uint32_t bottom);
void gfx_blit(struct surface *s, int x, int y, const uint32_t *px, int w, int h);
void gfx_icon(struct surface *s, int x, int y, const uint32_t *px, int size);
uint32_t gfx_mix(uint32_t a, uint32_t b, int t);
void gfx_blend(struct surface *s, int x, int y, int w, int h, uint32_t c, int alpha);
void gfx_round(struct surface *s, int x, int y, int w, int h, int r, uint32_t c, int alpha);
void gfx_round_frame(struct surface *s, int x, int y, int w, int h, int r, uint32_t c, int alpha);
void gfx_circle(struct surface *s, int cx, int cy, int r, uint32_t c);
void gfx_star(struct surface *s, int cx, int cy, int r, uint32_t inner, uint32_t outer);
int gfx_text_width(const char *str);
void gfx_text_shadow(struct surface *s, int x, int y, const char *str, uint32_t fg);
