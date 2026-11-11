#include <drivers/framebuffer.h>

struct fb_info fb;
static struct limine_framebuffer *lfb_info;

void fb_init(struct limine_framebuffer *lfb) {
    lfb_info = lfb;
    fb.addr = lfb->address;
    fb.width = lfb->width;
    fb.height = lfb->height;
    fb.pitch = lfb->pitch / 4;
}

static uint32_t channel(uint8_t v, uint8_t size, uint8_t shift) {
    uint64_t max = ((uint64_t)1 << size) - 1;
    return (uint32_t)((v * max / 255) << shift);
}

uint32_t fb_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return channel(r, lfb_info->red_mask_size, lfb_info->red_mask_shift)
         | channel(g, lfb_info->green_mask_size, lfb_info->green_mask_shift)
         | channel(b, lfb_info->blue_mask_size, lfb_info->blue_mask_shift);
}

void fb_fill_rect(int64_t x, int64_t y, int64_t w, int64_t h, uint32_t color) {
    int64_t x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int64_t x1 = x + w, y1 = y + h;
    if (x1 > (int64_t)fb.width) x1 = fb.width;
    if (y1 > (int64_t)fb.height) y1 = fb.height;
    for (int64_t py = y0; py < y1; py++) {
        volatile uint32_t *row = fb.addr + py * fb.pitch;
        for (int64_t px = x0; px < x1; px++)
            row[px] = color;
    }
}
