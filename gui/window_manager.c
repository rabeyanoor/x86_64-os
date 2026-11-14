#include <gui/window_manager.h>
#include <gui/desktop.h>
#include <gui/taskbar.h>
#include <gui/notification.h>
#include <gui/session.h>
#include <drivers/framebuffer.h>
#include <drivers/input.h>
#include <drivers/timer.h>
#include <process/scheduler.h>
#include <sync/sync.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <kernel/printk.h>
#include <drivers/serial.h>

static struct surface back;
static struct window *bottom;
static struct window *focus;
static struct window *all[MAX_WINDOWS];
static int window_count;
static int next_id = 1;
static mutex_t lock;
static volatile int dirty = 1;
static int mx, my;
static uint8_t last_buttons;
static struct window *dragging;
static int drag_dx, drag_dy, drag_x0, drag_y0;
static struct window *resizing;
static int resize_mx, resize_my, resize_w, resize_h;
static int current_desktop;

static const char *cursor_shape[16] = {
    "X          ", "XX         ", "X.X        ", "X..X       ",
    "X...X      ", "X....X     ", "X.....X    ", "X......X   ",
    "X.......X  ", "X........X ", "X.....XXXXX", "X..X..X    ",
    "X.X X..X   ", "XX  X..X   ", "X    X..X  ", "     XXXX  ",
};

void wm_lock(void) { mutex_lock(&lock); }
void wm_unlock(void) { mutex_unlock(&lock); }
void wm_dirty(void) { dirty = 1; }

int wm_window_count(void) { return window_count; }
struct window *wm_window(int i) { return i >= 0 && i < window_count ? all[i] : 0; }
struct window *wm_focus(void) { return focus; }
int wm_desktop(void) { return current_desktop; }
int wm_on_screen(struct window *w) { return w->visible && w->desktop == current_desktop; }

void wm_init(void) {
    back.w = fb.width;
    back.h = fb.height;
    back.px = kmalloc((uint64_t)back.w * back.h * 4);
    if (!back.px)
        panic("wm: no memory for the back buffer");
    gfx_noclip(&back);
    mx = back.w / 2;
    my = back.h / 2;
    desktop_init(back.w, back.h);
}

static void unlink_window(struct window *w) {
    struct window **pp = &bottom;
    while (*pp && *pp != w)
        pp = &(*pp)->above;
    if (*pp)
        *pp = w->above;
    w->above = 0;
}

static void raise_window(struct window *w) {
    unlink_window(w);
    struct window **pp = &bottom;
    while (*pp)
        pp = &(*pp)->above;
    *pp = w;
    focus = w;
}

static struct window *top_visible(void) {
    struct window *top = 0;
    for (struct window *w = bottom; w; w = w->above)
        if (wm_on_screen(w))
            top = w;
    return top;
}

void wm_switch_desktop(int desktop) {
    if (desktop < 0 || desktop >= DESKTOPS)
        return;
    current_desktop = desktop;
    focus = top_visible();
    dirty = 1;
    char line[32];
    ksnprintf(line, sizeof line, "wm: desktop %d\n", desktop + 1);
    serial_write(line);
}

void wm_move_to_desktop(struct window *w, int desktop) {
    if (desktop < 0 || desktop >= DESKTOPS)
        return;
    w->desktop = desktop;
    if (focus == w)
        focus = top_visible();
    dirty = 1;
    char line[64];
    ksnprintf(line, sizeof line, "wm: moved %s to desktop %d\n", w->title, desktop + 1);
    serial_write(line);
}

static struct window *create_locked(const char *title, int x, int y, int w, int h) {
    if (window_count >= MAX_WINDOWS)
        return 0;
    struct window *win = kzalloc(sizeof *win);
    if (!win)
        return 0;
    win->id = next_id++;
    strncpy(win->title, title, sizeof win->title - 1);
    win->x = x;
    win->y = y < TOPBAR_H + 6 ? TOPBAR_H + 6 : y;
    win->w = w;
    win->h = h;
    win->visible = 1;
    win->desktop = current_desktop;
    win->resizable = 1;
    win->min_w = w < 200 ? w : 200;
    win->min_h = h < 100 ? h : 100;
    all[window_count++] = win;
    raise_window(win);
    dirty = 1;
    return win;
}

struct window *wm_create(const char *title, int x, int y, int w, int h) {
    wm_lock();
    struct window *win = create_locked(title, x, y, w, h);
    wm_unlock();
    if (!win)
        panic("wm: too many windows");
    return win;
}

void wm_show(struct window *win) {
    win->visible = 1;
    win->desktop = current_desktop;
    raise_window(win);
    dirty = 1;
    char line[64];
    ksnprintf(line, sizeof line, "wm: show %s\n", win->title);
    serial_write(line);
}

void wm_hide(struct window *win) {
    win->visible = 0;
    if (focus == win)
        focus = top_visible();
    dirty = 1;
}

void wm_toggle(struct window *win) {
    if (wm_on_screen(win) && win == focus)
        wm_hide(win);
    else
        wm_show(win);
}

static void destroy_locked(struct window *w) {
    unlink_window(w);
    int j = 0;
    for (int i = 0; i < window_count; i++)
        if (all[i] != w)
            all[j++] = all[i];
    window_count = j;
    if (focus == w)
        focus = top_visible();
    if (dragging == w)
        dragging = 0;
    if (resizing == w)
        resizing = 0;
    kfree(w->content);
    kfree(w);
    dirty = 1;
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

static void present(void) {
    for (int y = 0; y < back.h; y++)
        memcpy((void *)(fb.addr + (uint64_t)y * fb.pitch), back.px + y * back.w, back.w * 4);
}

static void render(void) {
    gfx_noclip(&back);
    if (session_locked()) {
        login_draw(&back, mx, my);
        draw_cursor();
        present();
        return;
    }
    desktop_draw(&back);
    for (struct window *w = bottom; w; w = w->above)
        if (wm_on_screen(w))
            window_draw(w, &back, w == focus);
    taskbar_draw(&back, mx, my);
    if (menu_is_open())
        menu_draw(&back, mx, my);
    notification_draw(&back);
    draw_cursor();
    for (int y = 0; y < back.h; y++)
        memcpy((void *)(fb.addr + (uint64_t)y * fb.pitch), back.px + y * back.w, back.w * 4);
}

static void wm_thread(void *arg) {
    (void)arg;
    for (;;) {
        int notes = notification_tick();
        int clock = taskbar_clock_changed();
        if (dirty || notes || clock) {
            wm_lock();
            dirty = 0;
            render();
            wm_unlock();
        }
        sleep(33);
    }
}

void wm_start(void) {
    thread_create("wm", wm_thread, 0);
}

static struct window *window_at(int x, int y) {
    struct window *hit = 0;
    for (struct window *w = bottom; w; w = w->above)
        if (wm_on_screen(w) && x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + TITLE_H + w->h)
            hit = w;
    return hit;
}

static void close_window(struct window *w) {
    if (w->owner) {
        struct gui_event ev = { .type = GUI_CLOSE };
        window_push_event(w, &ev);
    }
    wm_hide(w);
}

void wm_mouse_at(uint16_t x, uint16_t y, uint8_t buttons) {
    int tx = (int)((uint32_t)x * (uint32_t)(back.w - 1) / 65535);
    int ty = (int)((uint32_t)y * (uint32_t)(back.h - 1) / 65535);
    wm_mouse(tx - mx, ty - my, buttons);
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
        if (dragging->y < TOPBAR_H)
            dragging->y = TOPBAR_H;
        if (dragging->y > back.h - TASKBAR_H - TITLE_H)
            dragging->y = back.h - TASKBAR_H - TITLE_H;
    }
    if (resizing) {
        int nw = resize_w + mx - resize_mx, nh = resize_h + my - resize_my;
        int max_w = back.w - resizing->x, max_h = back.h - TASKBAR_H - TITLE_H - resizing->y;
        if (max_h < resizing->min_h)
            max_h = resizing->min_h;
        if (nw > max_w) nw = max_w;
        if (nh > max_h) nh = max_h;
        if (nw < resizing->min_w) nw = resizing->min_w;
        if (nh < resizing->min_h) nh = resizing->min_h;
        if (nw != resizing->w || nh != resizing->h) {
            window_set_size(resizing, nw, nh);
            if (resizing->resize)
                resizing->resize(resizing);
            struct gui_event ev = { .type = GUI_RESIZE, .w = nw, .h = nh };
            window_push_event(resizing, &ev);
        }
    }
    if (released && dragging && my < TOPBAR_H) {
        int d = taskbar_desktop_at(&back, mx, my);
        if (d >= 0 && d != dragging->desktop) {
            dragging->x = drag_x0;
            dragging->y = drag_y0;
            wm_move_to_desktop(dragging, d);
        }
    }
    if (released)
        dragging = resizing = 0;

    if (session_locked()) {
        if (pressed)
            login_click(&back, mx, my);
        pressed = 0;
        dragging = resizing = 0;
    }
    if (pressed && menu_is_open()) {
        if (menu_click(&back, mx, my) || menu_inside(&back, mx, my)) {
            pressed = 0;
        } else {
            menu_close();
            pressed = !taskbar_is_menu_button(&back, mx, my);
        }
    }
    if (pressed) {
        if (!taskbar_click(&back, mx, my)) {
            struct window *w = window_at(mx, my);
            if (!w) {
                desktop_click(mx, my);
            } else {
                raise_window(w);
                if (window_hit_close(w, mx, my)) {
                    close_window(w);
                } else if (window_hit_min(w, mx, my)) {
                    wm_hide(w);
                } else if (window_hit_grip(w, mx, my)) {
                    resizing = w;
                    resize_mx = mx;
                    resize_my = my;
                    resize_w = w->w;
                    resize_h = w->h;
                } else if (window_hit_title(w, mx, my)) {
                    dragging = w;
                    drag_x0 = w->x;
                    drag_y0 = w->y;
                    drag_dx = mx - w->x;
                    drag_dy = my - w->y;
                } else {
                    int lx = mx - w->x, ly = my - w->y - TITLE_H;
                    struct gui_event ev = { .type = GUI_MOUSE, .x = lx, .y = ly };
                    window_push_event(w, &ev);
                    if (w->click)
                        w->click(w, lx, ly);
                }
            }
        }
    }
    dirty = 1;
    wm_unlock();
}

void wm_key(int key) {
    if (session_locked()) {
        login_key(key);
        return;
    }
    if (key >= KEY_F2 && key <= KEY_F5) {
        wm_lock();
        wm_switch_desktop(key - KEY_F2);
        wm_unlock();
        return;
    }
    wm_lock();
    struct window *w = focus && wm_on_screen(focus) ? focus : 0;
    if (w && w->owner) {
        struct gui_event ev = { .type = GUI_KEY, .key = key };
        window_push_event(w, &ev);
    }
    void (*handler)(struct window *, int) = w ? w->key : 0;
    wm_unlock();
    if (handler)
        handler(w, key);
}

static struct window *find_user(int owner, int id) {
    for (int i = 0; i < window_count; i++)
        if (all[i]->id == id && all[i]->owner == owner)
            return all[i];
    return 0;
}

int wm_user_create(int owner, const char *title, int w, int h) {
    if (w < 64 || h < 32 || w > back.w || h > back.h - TASKBAR_H - TOPBAR_H - TITLE_H)
        return -EINVAL;
    uint32_t *px = kmalloc((uint64_t)w * h * 4);
    if (!px)
        return -ENOMEM;
    for (int i = 0; i < w * h; i++)
        px[i] = rgb(245, 245, 245);
    wm_lock();
    int users = 0;
    for (int i = 0; i < window_count; i++)
        users += all[i]->owner != 0;
    int x = back.w - w - 40 - (users % 5) * 40, y = TOPBAR_H + 16 + (users % 5) * 40;
    if (x < 0)
        x = 0;
    if (y + h + TITLE_H > back.h - TASKBAR_H)
        y = TOPBAR_H;
    struct window *win = create_locked(title, x, y, w, h);
    int r = -ENOMEM;
    if (win) {
        win->owner = owner;
        win->content = px;
        win->cw = w;
        win->ch = h;
        win->min_w = w < 160 ? w : 160;
        win->min_h = h < 100 ? h : 100;
        r = win->id;
    } else {
        kfree(px);
    }
    wm_unlock();
    if (win) {
        char line[64];
        ksnprintf(line, sizeof line, "wm: show %s\n", title);
        serial_write(line);
    }
    return r;
}

int wm_user_update(int owner, int id, const uint32_t *pixels, int w, int h) {
    wm_lock();
    struct window *win = find_user(owner, id);
    int r = -EBADF;
    if (win) {
        int cw = w < win->cw ? w : win->cw, ch = h < win->ch ? h : win->ch;
        for (int y = 0; y < ch; y++)
            memcpy(win->content + y * win->cw, pixels + y * w, (uint64_t)cw * 4);
        dirty = 1;
        r = 0;
    }
    wm_unlock();
    return r;
}

int wm_user_event(int owner, int id, struct gui_event *out, int timeout_ms) {
    uint64_t start = uptime_ms();
    for (;;) {
        wm_lock();
        struct window *win = find_user(owner, id);
        if (!win) {
            wm_unlock();
            return -EBADF;
        }
        if (win->ev_count) {
            *out = win->events[win->ev_head];
            win->ev_head = (win->ev_head + 1) % WIN_EVENTS;
            win->ev_count--;
            wm_unlock();
            return 1;
        }
        wm_unlock();
        if (uptime_ms() - start >= (uint64_t)timeout_ms)
            return 0;
        sleep(5);
    }
}

void wm_destroy_owner(int owner) {
    if (!back.px)
        return;
    wm_lock();
    for (int i = window_count - 1; i >= 0; i--)
        if (all[i]->owner == owner)
            destroy_locked(all[i]);
    wm_unlock();
}
