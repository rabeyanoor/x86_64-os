#include <gui/widgets.h>

void widget_bar(struct surface *s, int x, int y, int w, int h, uint64_t value, uint64_t max, uint32_t color) {
    gfx_fill(s, x, y, w, h, rgb(215, 220, 230));
    int filled = max ? (int)(value * (uint64_t)w / max) : 0;
    if (filled > w)
        filled = w;
    gfx_fill(s, x, y, filled, h, color);
    gfx_frame(s, x, y, w, h, rgb(150, 160, 175));
}

void widget_graph(struct surface *s, int x, int y, int w, int h, const uint8_t *samples, int count, uint32_t color) {
    gfx_fill(s, x, y, w, h, rgb(20, 26, 36));
    for (int g = 1; g < 4; g++)
        gfx_fill(s, x, y + g * h / 4, w, 1, rgb(45, 55, 70));
    if (count < 2)
        return;
    int step = w / (count - 1) ? w / (count - 1) : 1;
    for (int i = 0; i < count; i++) {
        int bh = samples[i] * (h - 2) / 100;
        gfx_fill(s, x + i * step, y + h - 1 - bh, step > 1 ? step - 1 : 1, bh, color);
    }
    gfx_frame(s, x, y, w, h, rgb(90, 100, 120));
}
