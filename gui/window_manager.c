#include <gui/window_manager.h>
#include <drivers/framebuffer.h>
#include <drivers/rtc.h>
#include <drivers/input.h>
#include <drivers/timer.h>
#include <process/scheduler.h>
#include <sync/sync.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <kernel/printk.h>

#define MAX_WINDOWS 16

static struct surface back;
static struct window *bottom;
static struct window *focus;
static struct window *all[MAX_WINDOWS];
static int window_count;
static mutex_t lock;
static volatile int dirty = 1;
static int mx, my;
static uint8_t last_buttons;
static struct window *dragging;
static int drag_dx, drag_dy;
static struct window *resizing;
static int resize_mx, resize_my, resize_w, resize_h;
static int last_second = -1;

#define MENU_MAX 12
#define MENU_W 200
#define MENU_ITEM_H 26

struct menu_item {
    const char *label;
    void (*action)(void);
};

static struct menu_item menu[MENU_MAX];
static int menu_count;
static int menu_open;

void wm_menu_add(const char *label, void (*action)(void)) {
    if (menu_count < MENU_MAX) {
        menu[menu_count].label = label;
        menu[menu_count].action = action;
        menu_count++;
    }
}

static int menu_top(void) {
    return back.h - TASKBAR_H - menu_count * MENU_ITEM_H - 30;
}

static void draw_menu(void) {
    int y = menu_top();
    int h = menu_count * MENU_ITEM_H + 30;
    gfx_fill(&back, 4 + 4, y + 4, MENU_W, h, rgb(10, 20, 35));
    gfx_fill(&back, 4, y, MENU_W, h, rgb(245, 246, 250));
    gfx_vgradient(&back, 4, y, MENU_W, 26, rgb(70, 130, 220), rgb(35, 85, 170));
    gfx_text(&back, 14, y + 5, "MiniOS", rgb(255, 255, 255));
    for (int i = 0; i < menu_count; i++) {
        int iy = y + 30 + i * MENU_ITEM_H;
        int hover = mx >= 4 && mx < 4 + MENU_W && my >= iy && my < iy + MENU_ITEM_H;
        if (hover)
            gfx_fill(&back, 6, iy, MENU_W - 4, MENU_ITEM_H, rgb(200, 215, 240));
        gfx_text(&back, 18, iy + 5, menu[i].label, rgb(25, 30, 40));
    }
    gfx_frame(&back, 3, y - 1, MENU_W + 2, h + 2, rgb(20, 30, 50));
}

static int menu_click(void) {
    int y = menu_top() + 30;
    if (mx < 4 || mx >= 4 + MENU_W || my < y || my >= y + menu_count * MENU_ITEM_H)
        return 0;
    int i = (my - y) / MENU_ITEM_H;
    menu_open = 0;
    if (menu[i].action)
        menu[i].action();
    return 1;
}

void wm_hide(struct window *win) {
    win->visible = 0;
    if (focus == win)
        focus = 0;
    dirty = 1;
}

static const char *cursor_shape[16] = {
    "X          ", "XX         ", "X.X        ", "X..X       ",
    "X...X      ", "X....X     ", "X.....X    ", "X......X   ",
    "X.......X  ", "X........X ", "X.....XXXXX", "X..X..X    ",
    "X.X X..X   ", "XX  X..X   ", "X    X..X  ", "     XXXX  ",
};

void wm_lock(void) { mutex_lock(&lock); }
void wm_unlock(void) { mutex_unlock(&lock); }
void wm_dirty(void) { dirty = 1; }

void wm_init(void) {
    back.w = fb.width;
    back.h = fb.height;
    back.px = kmalloc((uint64_t)back.w * back.h * 4);
    if (!back.px)
        panic("wm: no memory for the back buffer");
    gfx_noclip(&back);
    mx = back.w / 2;
    my = back.h / 2;
}

static void unlink(struct window *w) {
    struct window **pp = &bottom;
    while (*pp && *pp != w)
        pp = &(*pp)->above;
    if (*pp)
        *pp = w->above;
    w->above = 0;
}

static void raise(struct window *w) {
    unlink(w);
    struct window **pp = &bottom;
    while (*pp)
        pp = &(*pp)->above;
    *pp = w;
    focus = w;
}

struct window *wm_create(const char *title, int x, int y, int w, int h) {
    struct window *win = kzalloc(sizeof *win);
    strncpy(win->title, title, sizeof win->title - 1);
    win->x = x;
    win->y = y;
    win->w = w;
    win->h = h;
    win->visible = 1;
    win->resizable = 1;
    win->min_w = w < 200 ? w : 200;
    win->min_h = h < 100 ? h : 100;
    wm_lock();
    if (window_count < MAX_WINDOWS)
        all[window_count++] = win;
    raise(win);
    dirty = 1;
    wm_unlock();
    return win;
}

void wm_show(struct window *win) {
    win->visible = 1;
    raise(win);
    dirty = 1;
}

static struct window *top_visible(void) {
    struct window *top = 0;
    for (struct window *w = bottom; w; w = w->above)
        if (w->visible)
            top = w;
    return top;
}

static void draw_window(struct window *w) {
    int active = w == focus;
    gfx_noclip(&back);
    gfx_fill(&back, w->x + 4, w->y + 4, w->w, w->h + TITLE_H, rgb(10, 20, 35));
    gfx_vgradient(&back, w->x, w->y, w->w, TITLE_H,
                  active ? rgb(70, 130, 220) : rgb(120, 130, 145),
                  active ? rgb(35, 85, 170) : rgb(90, 100, 115));
    gfx_clip(&back, w->x, w->y, w->w - 24, TITLE_H);
    gfx_text(&back, w->x + 8, w->y + 3, w->title, rgb(255, 255, 255));
    gfx_noclip(&back);
    int bx = w->x + w->w - 20, by = w->y + 3;
    gfx_fill(&back, bx, by, 16, 16, active ? rgb(220, 70, 60) : rgb(150, 150, 160));
    gfx_char(&back, bx + 4, by, 'x', rgb(255, 255, 255));
    gfx_fill(&back, w->x, w->y + TITLE_H, w->w, w->h, rgb(245, 245, 245));
    gfx_clip(&back, w->x, w->y + TITLE_H, w->w, w->h);
    if (w->draw)
        w->draw(w, &back, w->x, w->y + TITLE_H);
    gfx_noclip(&back);
    if (w->resizable) {
        int rx = w->x + w->w - 4, ry = w->y + TITLE_H + w->h - 4;
        for (int a = 0; a < 3; a++)
            for (int b = 0; a + b < 3; b++)
                gfx_fill(&back, rx - 4 * a - 2, ry - 4 * b - 2, 2, 2, rgb(130, 140, 160));
    }
    gfx_frame(&back, w->x - 1, w->y - 1, w->w + 2, w->h + TITLE_H + 2, rgb(20, 30, 50));
}

static void draw_taskbar(void) {
    int y = back.h - TASKBAR_H;
    gfx_vgradient(&back, 0, y, back.w, TASKBAR_H, rgb(40, 48, 62), rgb(22, 27, 36));
    gfx_fill(&back, 0, y, back.w, 1, rgb(90, 100, 120));
    gfx_fill(&back, 6, y + 4, 88, TASKBAR_H - 8, rgb(70, 130, 220));
    gfx_text(&back, 14, y + 6, "MiniOS", rgb(255, 255, 255));
    int x = 104;
    for (int i = 0; i < window_count; i++) {
        struct window *w = all[i];
        uint32_t c = w == focus && w->visible ? rgb(90, 105, 130) : rgb(55, 63, 80);
        gfx_fill(&back, x, y + 4, 120, TASKBAR_H - 8, c);
        gfx_clip(&back, x, y, 116, TASKBAR_H);
        gfx_text(&back, x + 6, y + 6, w->title, w->visible ? rgb(255, 255, 255) : rgb(160, 165, 175));
        gfx_noclip(&back);
        x += 126;
    }
    struct rtc_time t;
    rtc_local(&t);
    last_second = t.second;
    char clock[32];
    ksnprintf(clock, sizeof clock, "%04d-%02d-%02d %02d:%02d:%02d", t.year, t.month, t.day, t.hour, t.minute, t.second);
    gfx_text(&back, back.w - 8 * 19 - 10, y + 6, clock, rgb(230, 230, 230));
}

static void draw_cursor(void) {
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 11; x++) {
            int px = mx + x, py = my + y;
            if (px >= back.w || py >= back.h)
                continue;
            char c = cursor_shape[y][x];
            if (c == 'X')
                back.px[py * back.w + px] = 0;
            else if (c == '.')
                back.px[py * back.w + px] = rgb(255, 255, 255);
        }
}

static void render(void) {
    gfx_noclip(&back);
    gfx_vgradient(&back, 0, 0, back.w, back.h - TASKBAR_H, rgb(30, 58, 95), rgb(12, 24, 42));
    gfx_text(&back, back.w - 8 * 10 - 16, back.h - TASKBAR_H - 28, "MiniOS", rgb(70, 100, 140));
    for (struct window *w = bottom; w; w = w->above)
        if (w->visible)
            draw_window(w);
    draw_taskbar();
    if (menu_open)
        draw_menu();
    draw_cursor();
    for (int y = 0; y < back.h; y++)
        memcpy((void *)(fb.addr + (uint64_t)y * fb.pitch), back.px + y * back.w, back.w * 4);
}

static void wm_thread(void *arg) {
    (void)arg;
    for (;;) {
        struct rtc_time t;
        rtc_read(&t);
        if (t.second != last_second)
            dirty = 1;
        if (dirty) {
            wm_lock();
            dirty = 0;
            render();
            wm_unlock();
        }
        sleep(20);
    }
}

void wm_start(void) {
    thread_create("wm", wm_thread, 0);
}

static struct window *window_at(int x, int y) {
    struct window *hit = 0;
    for (struct window *w = bottom; w; w = w->above)
        if (w->visible && x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + TITLE_H + w->h)
            hit = w;
    return hit;
}

static void taskbar_click(int x) {
    int i = (x - 104) / 126;
    if (x < 104 || i >= window_count || (x - 104) % 126 >= 120)
        return;
    struct window *w = all[i];
    if (w->visible && w == focus) {
        w->visible = 0;
        focus = top_visible();
    } else {
        wm_show(w);
    }
}

void wm_mouse(int dx, int dy, uint8_t buttons) {
    wm_lock();
    mx += dx;
    my += dy;
    if (mx < 0) mx = 0;
    if (my < 0) my = 0;
    if (mx >= back.w) mx = back.w - 1;
    if (my >= back.h) my = back.h - 1;
    int pressed = (buttons & MOUSE_LEFT) && !(last_buttons & MOUSE_LEFT);
    int released = !(buttons & MOUSE_LEFT) && (last_buttons & MOUSE_LEFT);
    last_buttons = buttons;

    if (dragging) {
        dragging->x = mx - drag_dx;
        dragging->y = my - drag_dy;
        if (dragging->y < 0)
            dragging->y = 0;
        if (dragging->y > back.h - TASKBAR_H - TITLE_H)
            dragging->y = back.h - TASKBAR_H - TITLE_H;
    }
    if (resizing) {
        int nw = resize_w + mx - resize_mx, nh = resize_h + my - resize_my;
        int max_w = back.w - resizing->x, max_h = back.h - TASKBAR_H - TITLE_H - resizing->y;
        if (nw > max_w) nw = max_w;
        if (nh > max_h) nh = max_h;
        if (nw < resizing->min_w) nw = resizing->min_w;
        if (nh < resizing->min_h) nh = resizing->min_h;
        if (nw != resizing->w || nh != resizing->h) {
            resizing->w = nw;
            resizing->h = nh;
            if (resizing->resize)
                resizing->resize(resizing);
        }
    }
    if (released)
        dragging = resizing = 0;
    if (pressed && menu_open && menu_click()) {
        pressed = 0;
    } else if (pressed && my >= back.h - TASKBAR_H && mx < 100) {
        menu_open = !menu_open;
        pressed = 0;
    } else if (pressed) {
        menu_open = 0;
    }
    if (pressed) {
        if (my >= back.h - TASKBAR_H) {
            taskbar_click(mx);
        } else {
            struct window *w = window_at(mx, my);
            if (w) {
                raise(w);
                int lx = mx - w->x, ly = my - w->y;
                if (ly < TITLE_H && lx >= w->w - 20 && lx < w->w - 4) {
                    w->visible = 0;
                    focus = top_visible();
                } else if (w->resizable && lx >= w->w - 14 && ly >= TITLE_H + w->h - 14) {
                    resizing = w;
                    resize_mx = mx;
                    resize_my = my;
                    resize_w = w->w;
                    resize_h = w->h;
                } else if (ly < TITLE_H) {
                    dragging = w;
                    drag_dx = lx;
                    drag_dy = ly;
                } else if (w->click) {
                    w->click(w, lx, ly - TITLE_H);
                }
            }
        }
    }
    dirty = 1;
    wm_unlock();
}

void wm_key(int key) {
    wm_lock();
    struct window *w = focus && focus->visible ? focus : 0;
    wm_unlock();
    if (w && w->key)
        w->key(w, key);
}
