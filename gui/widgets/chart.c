#include <gui/widgets.h>

void widget_bar(struct surface *s, int x, int y, int w, int h, uint64_t value, uint64_t max, uint32_t color) {
    gfx_fill(s, x, y, w, h, rgb(215, 220, 230));
    int filled = max ? (int)(value * (uint64_t)w / max) : 0;
    if (filled > w)
        filled = w;
    gfx_fill(s, x, y, filled, h, color);
    gfx_frame(s, x, y, w, h, rgb(150, 160, 175));
}
