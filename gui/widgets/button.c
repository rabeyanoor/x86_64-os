#include <gui/widgets.h>
#include <lib/string.h>

int widget_inside(int px, int py, int x, int y, int w, int h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}

void widget_button(struct surface *s, int x, int y, int w, int h, const char *label, uint32_t bg, int active) {
    gfx_fill(s, x, y, w, h, bg);
    gfx_frame(s, x, y, w, h, active ? rgb(30, 60, 140) : rgb(150, 160, 175));
    if (active)
        gfx_frame(s, x + 1, y + 1, w - 2, h - 2, rgb(30, 60, 140));
    int tw = 8 * (int)strlen(label);
    gfx_text(s, x + (w - tw) / 2, y + (h - 16) / 2, label, rgb(20, 25, 35));
}

void widget_label(struct surface *s, int x, int y, const char *text, uint32_t color) {
    gfx_text(s, x, y, text, color);
}
