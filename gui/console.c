#include <gui/console.h>
#include <drivers/framebuffer.h>
#include <gui/font.h>
#include <gui/cursor.h>
#include <lib/string.h>

static uint64_t cols, rows, cx, cy;
static const uint64_t top = FONT_H;

void (*console_hook)(char c);
static uint32_t fg_color, bg_color;

void console_init(uint32_t fg, uint32_t bg) {
    fg_color = fg;
    bg_color = bg;
    cols = fb.width / FONT_W;
    rows = fb.height / FONT_H - 1;
    cx = cy = 0;
    fb_fill_rect(0, 0, fb.width, fb.height, bg);
}

void console_set_color(uint32_t fg, uint32_t bg) {
    fg_color = fg;
    bg_color = bg;
}

void console_draw_char(int64_t x, int64_t y, char c, uint32_t fg, uint32_t bg) {
    unsigned char ch = (unsigned char)c;
    if (ch < 32 || ch > 126)
        ch = '?';
    const uint8_t *glyph = font8x16[ch - 32];
    for (int gy = 0; gy < FONT_H; gy++)
        for (int gx = 0; gx < FONT_W; gx++)
            fb_putpixel(x + gx, y + gy, (glyph[gy] & (0x80 >> gx)) ? fg : bg);
}

static void scroll(void) {
    uint64_t line = fb.pitch * FONT_H;
    volatile uint32_t *base = fb.addr + top * fb.pitch;
    for (uint64_t i = 0; i < (rows - 1) * line; i++)
        base[i] = base[i + line];
    fb_fill_rect(0, top + (rows - 1) * FONT_H, fb.width, FONT_H, bg_color);
    cy = rows - 1;
}

static void put(char c) {
    switch (c) {
    case '\f':
        fb_fill_rect(0, top, fb.width, rows * FONT_H, bg_color);
        cx = cy = 0;
        return;
    case '\n':
        cx = 0;
        cy++;
        break;
    case '\r':
        cx = 0;
        break;
    case '\t':
        cx = (cx + 4) & ~3ULL;
        break;
    case '\b':
        if (cx > 0) {
            cx--;
            console_draw_char(cx * FONT_W, top + cy * FONT_H, ' ', fg_color, bg_color);
        }
        return;
    default:
        console_draw_char(cx * FONT_W, top + cy * FONT_H, c, fg_color, bg_color);
        cx++;
    }
    if (cx >= cols) {
        cx = 0;
        cy++;
    }
    if (cy >= rows)
        scroll();
}

void console_putc(char c) {
    if (console_hook) {
        console_hook(c);
        return;
    }
    if (cols == 0)
        return;
    cursor_hide();
    put(c);
    cursor_show();
}

void console_write(const char *s) {
    while (*s)
        console_putc(*s++);
}
