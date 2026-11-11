#pragma once

#include <stdint.h>
#include <kernel/limine.h>

struct fb_info {
    volatile uint32_t *addr;
    uint64_t width, height;
    uint64_t pitch;
};

extern struct fb_info fb;

void fb_init(struct limine_framebuffer *lfb);
uint32_t fb_rgb(uint8_t r, uint8_t g, uint8_t b);
void fb_fill_rect(int64_t x, int64_t y, int64_t w, int64_t h, uint32_t color);

static inline void fb_putpixel(int64_t x, int64_t y, uint32_t color) {
    if (x >= 0 && y >= 0 && (uint64_t)x < fb.width && (uint64_t)y < fb.height)
        fb.addr[(uint64_t)y * fb.pitch + (uint64_t)x] = color;
}
