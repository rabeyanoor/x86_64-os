#include <gui/cursor.h>
#include <drivers/framebuffer.h>
#include <arch/io.h>

#define CW 11
#define CH 16

static const char *shape[CH] = {
    "X          ",
    "XX         ",
    "X.X        ",
    "X..X       ",
    "X...X      ",
    "X....X     ",
    "X.....X    ",
    "X......X   ",
    "X.......X  ",
    "X........X ",
    "X.....XXXXX",
    "X..X..X    ",
    "X.X X..X   ",
    "XX  X..X   ",
    "X    X..X  ",
    "     XXXX  ",
};

static int64_t cx, cy;
static int active, hidden;
static uint32_t saved[CH][CW];

static void save_and_draw(void) {
    uint32_t black = fb_rgb(0, 0, 0), white = fb_rgb(255, 255, 255);
    for (int y = 0; y < CH; y++) {
        for (int x = 0; x < CW; x++) {
            int64_t px = cx + x, py = cy + y;
            if (px < 0 || py < 0 || (uint64_t)px >= fb.width || (uint64_t)py >= fb.height)
                continue;
            saved[y][x] = fb.addr[py * fb.pitch + px];
            if (shape[y][x] == 'X')
                fb.addr[py * fb.pitch + px] = black;
            else if (shape[y][x] == '.')
                fb.addr[py * fb.pitch + px] = white;
        }
    }
}

static void restore(void) {
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            int64_t px = cx + x, py = cy + y;
            if (px >= 0 && py >= 0 && (uint64_t)px < fb.width && (uint64_t)py < fb.height)
                fb.addr[py * fb.pitch + px] = saved[y][x];
        }
}

void cursor_init(int64_t x, int64_t y) {
    cx = x;
    cy = y;
    hidden = 0;
    active = 1;
    save_and_draw();
}

void cursor_move(int64_t dx, int64_t dy) {
    uint64_t flags = irq_save();
    if (active && !hidden)
        restore();
    cx += dx;
    cy += dy;
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx >= (int64_t)fb.width) cx = fb.width - 1;
    if (cy >= (int64_t)fb.height) cy = fb.height - 1;
    if (active && !hidden)
        save_and_draw();
    irq_restore(flags);
}

int64_t cursor_x(void) { return cx; }
int64_t cursor_y(void) { return cy; }

void cursor_hide(void) {
    uint64_t flags = irq_save();
    if (active && hidden++ == 0)
        restore();
    irq_restore(flags);
}

void cursor_show(void) {
    uint64_t flags = irq_save();
    if (active && hidden > 0 && --hidden == 0)
        save_and_draw();
    irq_restore(flags);
}
