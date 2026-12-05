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
#include <gui/settings.h>
#include <gui/overview.h>
#include <gui/ui.h>
#include <gui/apps.h>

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
static int overview;
static int snap_hint;
static volatile int shot_pending;
static struct window *title_win;
static uint64_t title_ms;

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
int wm_screen_w(void) { return back.w; }
int wm_screen_h(void) { return back.h; }
int wm_overview_open(void) { return overview; }


static int work_h(void) {
    return back.h - TASKBAR_H - TOPBAR_H - TITLE_H;
}

static void set_geometry(struct window *w, int x, int y, int nw, int nh) {
    w->x = x;
    w->y = y;
    if (!w->resizable || (nw == w->w && nh == w->h))
        return;
    if (nw < w->min_w)
        nw = w->min_w;
    if (nh < w->min_h)
        nh = w->min_h;
    if (window_set_size(w, nw, nh))
        return;
    if (w->resize)
        w->resize(w);
    struct gui_event ev = { .type = GUI_RESIZE, .w = nw, .h = nh };
    window_push_event(w, &ev);
}

static void remember(struct window *w) {
    if (w->maximized || w->snapped)
        return;
    w->rx = w->x;
    w->ry = w->y;
    w->rw = w->w;
    w->rh = w->h;
}

static void restore_locked(struct window *w) {
    if (!w->maximized && !w->snapped)
        return;
    w->maximized = w->snapped = 0;
    set_geometry(w, w->rx, w->ry, w->rw, w->rh);
}

static void snap_locked(struct window *w, int where) {
    if (where == SNAP_NONE) {
        restore_locked(w);
        return;
    }
    remember(w);
    int half = back.w / 2;
    if (where == SNAP_MAX) {
        if (!w->resizable)
            return;
        w->snapped = 0;
        w->maximized = 1;
        set_geometry(w, 0, TOPBAR_H, back.w, work_h());
    } else {
        w->maximized = 0;
        w->snapped = where;
        int x = where == SNAP_LEFT ? 0 : (w->resizable ? half : back.w - w->w);
        set_geometry(w, x, TOPBAR_H, w->resizable ? half : w->w, w->resizable ? work_h() : w->h);
    }
    static const char *const names[] = { "none", "left", "right", "max" };
    char line[80];
    ksnprintf(line, sizeof line, "wm: snap %s %s\n", w->title, names[where]);
    serial_write(line);
}

void wm_snap(struct window *w, int where) {
    wm_lock();
    snap_locked(w, where);
    dirty = 1;
    wm_unlock();
}

void wm_maximize(struct window *w) {
    wm_lock();
    if (w->maximized)
        restore_locked(w);
    else
        snap_locked(w, SNAP_MAX);
    dirty = 1;
    wm_unlock();
}

void wm_restore(struct window *w) {
    wm_lock();
    restore_locked(w);
    dirty = 1;
    wm_unlock();
}

static void tile_locked(void) {
    struct window *list[MAX_WINDOWS];
    int n = 0;
    for (struct window *w = bottom; w; w = w->above)
        if (wm_on_screen(w))
            list[n++] = w;
    if (!n)
        return;
    int cols = 1;
    while (cols * cols < n)
        cols++;
    int rows = (n + cols - 1) / cols;
    int cw = back.w / cols, ch = (back.h - TASKBAR_H - TOPBAR_H) / rows;
    for (int i = 0; i < n; i++) {
        struct window *w = list[i];
        remember(w);
        w->maximized = 0;
        w->snapped = SNAP_LEFT;
        int x = (i % cols) * cw, y = TOPBAR_H + (i / cols) * ch;
        if (w->resizable) {
            set_geometry(w, x, y, cw, ch - TITLE_H);
        } else {
            int ox = x + (cw - w->w) / 2, oy = y + (ch - TITLE_H - w->h) / 2;
            w->x = ox < x ? x : ox;
            w->y = oy < y ? y : oy;
        }
    }
    char line[48];
    ksnprintf(line, sizeof line, "wm: tiled %d windows\n", n);
    serial_write(line);
}

void wm_tile(void) {
    wm_lock();
    tile_locked();
    dirty = 1;
    wm_unlock();
}

void wm_screenshot(void) {
    shot_pending = 1;
    dirty = 1;
}

static void take_shot(void) {
    if (!shot_pending)
        return;
    shot_pending = 0;
    screenshot_save(back.px, back.w, back.h);
}

void wm_overview(int open) {
    overview = open;
    dirty = 1;
    serial_write(open ? "wm: overview open\n" : "wm: overview closed\n");
}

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
    int k = settings.large_pointer ? 2 : 1;
    for (int y = 0; y < 16 * k; y++)
        for (int x = 0; x < 11 * k; x++) {
            int px = mx + x, py = my + y;
            if (px >= back.w || py >= back.h)
                continue;
            char c = cursor_shape[y / k][x / k];
            if (c == 'X')
                back.px[py * back.w + px] = 0;
            else if (c == '.')
                back.px[py * back.w + px] = rgb(255, 255, 255);
        }
}

static int snap_target(void) {
    if (!dragging)
        return SNAP_NONE;
    if (mx <= 2)
        return SNAP_LEFT;
    if (mx >= back.w - 3)
        return SNAP_RIGHT;
    if (my < TOPBAR_H && taskbar_desktop_at(&back, mx, my) < 0 && dragging->resizable)
        return SNAP_MAX;
    return SNAP_NONE;
}

static void draw_snap_hint(void) {
    if (snap_hint == SNAP_NONE)
        return;
    int x = 0, w = back.w, h = back.h - TASKBAR_H - TOPBAR_H;
    if (snap_hint == SNAP_LEFT)
        w = back.w / 2;
    if (snap_hint == SNAP_RIGHT) {
        x = back.w / 2;
        w = back.w - x;
    }
    gfx_round(&back, x + 8, TOPBAR_H + 8, w - 16, h - 16, 14, theme_color(0), 70);
    gfx_round_frame(&back, x + 8, TOPBAR_H + 8, w - 16, h - 16, 14, theme_color(0), 220);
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
    if (overview) {
        desktop_draw_rows(&back, 0, back.h);
        overview_draw(&back, mx, my);
        topbar_draw(&back, mx, my);
        take_shot();
        notification_draw(&back);
        draw_cursor();
        present();
        return;
    }
    desktop_draw(&back);
    for (struct window *w = bottom; w; w = w->above)
        if (wm_on_screen(w))
            window_draw(w, &back, w == focus);
    draw_snap_hint();
    taskbar_draw(&back, mx, my);
    if (menu_is_open())
        menu_draw(&back, mx, my);
    take_shot();
    notification_draw(&back);
    draw_cursor();
    present();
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

void wm_wheel(int delta) {
    if (session_locked())
        return;
    wm_lock();
    struct window *w = window_at(mx, my);
    void (*handler)(struct window *, int) = w ? w->scroll : 0;
    wm_unlock();
    if (handler)
        handler(w, delta);
}

void wm_mouse_at(uint16_t x, uint16_t y, uint8_t buttons) {
    int tx = (int)((uint32_t)x * (uint32_t)(back.w - 1) / 65535);
    int ty = (int)((uint32_t)y * (uint32_t)(back.h - 1) / 65535);
    if (tx < 0) tx = 0;
    if (ty < 0) ty = 0;
    if (tx >= (int)back.w) tx = (int)back.w - 1;
    if (ty >= (int)back.h) ty = (int)back.h - 1;
    wm_mouse(tx - mx, ty - my, buttons);
    wm_lock();
    mx = tx;
    my = ty;
    dirty = 1;
    wm_unlock();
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

    if (dragging && (dragging->maximized || dragging->snapped) && (dx || dy)) {
        int rel = dragging->w ? (mx - dragging->x) * 1000 / dragging->w : 500;
        restore_locked(dragging);
        drag_dx = dragging->w * rel / 1000;
        drag_x0 = dragging->x;
        drag_y0 = dragging->y;
    }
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
    snap_hint = snap_target();
    if (released && dragging && my < TOPBAR_H) {
        int d = taskbar_desktop_at(&back, mx, my);
        if (d >= 0 && d != dragging->desktop) {
            dragging->x = drag_x0;
            dragging->y = drag_y0;
            wm_move_to_desktop(dragging, d);
            snap_hint = SNAP_NONE;
        }
    }
    if (released && dragging && snap_hint != SNAP_NONE)
        snap_locked(dragging, snap_hint);
    if (released)
        snap_hint = SNAP_NONE;
    if (released)
        dragging = resizing = 0;

    if (session_locked()) {
        if (pressed)
            login_click(&back, mx, my);
        pressed = 0;
        dragging = resizing = 0;
    }
    if (pressed && overview) {
        pressed = 0;
        if (my < TOPBAR_H) {
            taskbar_click(&back, mx, my);
        } else {
            int d = overview_click(&back, mx, my);
            if (d == OVERVIEW_ADD_TILE) {
                tile_locked();
                wm_overview(0);
            } else if (d >= 0) {
                wm_switch_desktop(d);
                wm_overview(0);
            } else if (d == OVERVIEW_OUTSIDE) {
                wm_overview(0);
            }
        }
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
                uint64_t now = uptime_ms();
                int twice = window_hit_title(w, mx, my) && title_win == w && now - title_ms < 450;
                title_win = window_hit_title(w, mx, my) ? w : 0;
                title_ms = now;
                if (window_hit_close(w, mx, my)) {
                    close_window(w);
                } else if (window_hit_max(w, mx, my) || (twice && w->resizable && !window_hit_min(w, mx, my))) {
                    if (w->maximized)
                        restore_locked(w);
                    else
                        snap_locked(w, SNAP_MAX);
                    title_win = 0;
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
        wm_overview(0);
        wm_unlock();
        return;
    }
    if (key == KEY_PRINT) {
        wm_screenshot();
        return;
    }
    if (key == KEY_F6 || (key == KEY_ESC && overview)) {
        wm_lock();
        menu_close();
        wm_overview(key == KEY_F6 ? !overview : 0);
        wm_unlock();
        return;
    }
    if (menu_is_open()) {
        wm_lock();
        menu_key(key);
        dirty = 1;
        wm_unlock();
        return;
    }
    if (key >= KEY_F7 && key <= KEY_F10) {
        wm_lock();
        struct window *t = focus && wm_on_screen(focus) ? focus : 0;
        if (key == KEY_F10)
            tile_locked();
        else if (t && key == KEY_F9)
            t->maximized ? restore_locked(t) : snap_locked(t, SNAP_MAX);
        else if (t)
            snap_locked(t, t->snapped == (key == KEY_F7 ? SNAP_LEFT : SNAP_RIGHT) ? SNAP_NONE
                                                                                 : key == KEY_F7 ? SNAP_LEFT : SNAP_RIGHT);
        dirty = 1;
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
