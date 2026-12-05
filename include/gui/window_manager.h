#pragma once

#include <stdint.h>
#include <gui/graphics.h>
#include <uapi/abi.h>

#define TITLE_H     26
#define TOPBAR_H    30
#define TASKBAR_H   72
#define MAX_WINDOWS 24
#define WIN_EVENTS  256
#define DESKTOPS    4

struct window {
    int id;
    int x, y, w, h;
    char title[32];
    int visible;
    void (*draw)(struct window *win, struct surface *s, int x, int y);
    void (*key)(struct window *win, int key);
    void (*click)(struct window *win, int x, int y);
    void (*resize)(struct window *win);
    void (*scroll)(struct window *win, int delta);
    void *data;
    struct window *above;
    int resizable, min_w, min_h;
    int owner;
    int desktop;
    uint32_t *content;
    int cw, ch;
    struct gui_event events[WIN_EVENTS];
    int ev_head, ev_count;
    int maximized, snapped;
    int rx, ry, rw, rh;
};

enum { SNAP_NONE, SNAP_LEFT, SNAP_RIGHT, SNAP_MAX };

void wm_init(void);
void wm_start(void);
struct window *wm_create(const char *title, int x, int y, int w, int h);
void wm_show(struct window *win);
void wm_hide(struct window *win);
void wm_toggle(struct window *win);
void wm_mouse(int dx, int dy, uint8_t buttons);
void wm_mouse_at(uint16_t x, uint16_t y, uint8_t buttons);
void wm_key(int key);
void wm_wheel(int delta);
void wm_lock(void);
void wm_unlock(void);
void wm_dirty(void);
int wm_window_count(void);
struct window *wm_window(int index);
struct window *wm_focus(void);
int wm_desktop(void);
void wm_switch_desktop(int desktop);
int wm_on_screen(struct window *w);
void wm_move_to_desktop(struct window *w, int desktop);
void wm_maximize(struct window *w);
void wm_snap(struct window *w, int where);
void wm_restore(struct window *w);
void wm_tile(void);
void wm_overview(int open);
void wm_screenshot(void);
int wm_overview_open(void);
int wm_screen_w(void);
int wm_screen_h(void);

int wm_user_create(int owner, const char *title, int w, int h);
int wm_user_update(int owner, int id, const uint32_t *pixels, int w, int h);
int wm_user_event(int owner, int id, struct gui_event *out, int timeout_ms);
void wm_destroy_owner(int owner);

void window_draw(struct window *w, struct surface *back, int focused);
int window_hit_close(struct window *w, int x, int y);
int window_hit_min(struct window *w, int x, int y);
int window_hit_max(struct window *w, int x, int y);
int window_hit_grip(struct window *w, int x, int y);
int window_hit_title(struct window *w, int x, int y);
void window_push_event(struct window *w, const struct gui_event *ev);
int window_set_size(struct window *w, int width, int height);
