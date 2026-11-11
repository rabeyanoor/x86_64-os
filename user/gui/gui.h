#pragma once

#include <libc.h>

struct canvas {
    uint32_t *px;
    int w, h;
};

#define RGB(r, g, b) ((uint32_t)(r) << 16 | (uint32_t)(g) << 8 | (uint32_t)(b))

int gui_window(const char *title, int w, int h, struct canvas *c);
int gui_present(int win, struct canvas *c);
int gui_event(int win, struct gui_event *ev, int timeout_ms);
int gui_resize(struct canvas *c, int w, int h);
int gui_notify(const char *text);

void gui_fill(struct canvas *c, int x, int y, int w, int h, uint32_t color);
void gui_frame(struct canvas *c, int x, int y, int w, int h, uint32_t color);
void gui_char(struct canvas *c, int x, int y, char ch, uint32_t color);
void gui_text(struct canvas *c, int x, int y, const char *s, uint32_t color);
void gui_button(struct canvas *c, int x, int y, int w, int h, const char *label, uint32_t bg);
void gui_bar(struct canvas *c, int x, int y, int w, int h, uint64_t value, uint64_t max, uint32_t color);
void gui_graph(struct canvas *c, int x, int y, int w, int h, const uint8_t *samples, int count, uint32_t color);
int gui_inside(int px, int py, int x, int y, int w, int h);
