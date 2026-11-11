#pragma once

#include <stdint.h>
#include <gui/graphics.h>

#define TITLE_H 22
#define TASKBAR_H 28

struct window {
    int x, y, w, h;
    char title[32];
    int visible;
    void (*draw)(struct window *win, struct surface *s, int x, int y);
    void (*key)(struct window *win, int key);
    void (*click)(struct window *win, int x, int y);
    void (*resize)(struct window *win);
    int resizable, min_w, min_h;
    void *data;
    struct window *above;
};

void wm_init(void);
void wm_start(void);
struct window *wm_create(const char *title, int x, int y, int w, int h);
void wm_show(struct window *win);
void wm_mouse(int dx, int dy, uint8_t buttons);
void wm_key(int key);
void wm_lock(void);
void wm_unlock(void);
void wm_dirty(void);
void wm_menu_add(const char *label, void (*action)(void));
void wm_hide(struct window *win);
