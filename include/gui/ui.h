#pragma once

#include <stdint.h>
#include <gui/graphics.h>

enum {
    UC_BG, UC_SIDE, UC_CARD, UC_LINE, UC_TEXT, UC_DIM, UC_TRACK, UC_MUTED,
    UC_GLASS, UC_GLASS_TEXT, UC_GLASS_DIM, UC_GLASS_EDGE, UC_TITLE_TOP, UC_TITLE_BOTTOM, UC_TITLE_TEXT,
    UC_COUNT,
};

#define UI_BG      ui_color(UC_BG)
#define UI_SIDE    ui_color(UC_SIDE)
#define UI_CARD    ui_color(UC_CARD)
#define UI_LINE    ui_color(UC_LINE)
#define UI_TEXT    ui_color(UC_TEXT)
#define UI_DIM     ui_color(UC_DIM)
#define UI_TRACK   ui_color(UC_TRACK)
#define UI_MUTED   ui_color(UC_MUTED)
#define UI_GLASS   ui_color(UC_GLASS)
#define UI_GLASS_TEXT ui_color(UC_GLASS_TEXT)
#define UI_GLASS_DIM  ui_color(UC_GLASS_DIM)
#define UI_GLASS_EDGE ui_color(UC_GLASS_EDGE)
#define UI_GOOD    0x4FC98A
#define UI_WARN    0xF0B43C
#define UI_BAD     0xE6505A

uint32_t ui_color(int which);
uint32_t ui_accent(void);
int ui_light(void);
void ui_glass(struct surface *s, int x, int y, int w, int h, int r, int alpha);
void ui_section(struct surface *s, int x, int y, int w, const char *title);
void ui_checkbox(struct surface *s, int x, int y, int on);
void ui_radio(struct surface *s, int x, int y, const char *label, int on, int enabled);
void ui_field(struct surface *s, int x, int y, int w, const char *text, const char *hint, int focused);
void ui_gauge(struct surface *s, int cx, int cy, int r, int percent, uint32_t color, const char *label);
void ui_shield(struct surface *s, int cx, int cy, int size, uint32_t c);
void ui_refresh_icon(struct surface *s, int cx, int cy, int r, uint32_t c);
void ui_disk(struct surface *s, int x, int y, uint32_t c);
void ui_background(struct surface *s, int x, int y, int w, int h);
void ui_card(struct surface *s, int x, int y, int w, int h);
void ui_sidebar(struct surface *s, int x, int y, int w, int h);
void ui_side_item(struct surface *s, int x, int y, int w, const char *label, uint32_t dot, int active);
void ui_button(struct surface *s, int x, int y, int w, int h, const char *label, int primary);
void ui_toggle(struct surface *s, int x, int y, int on);
void ui_progress(struct surface *s, int x, int y, int w, int h, int percent);
void ui_ring(struct surface *s, int cx, int cy, int r, int percent, uint32_t color);
void ui_arc(struct surface *s, int cx, int cy, int r, int thick, int from, int to, uint32_t color);
void ui_triangle(struct surface *s, int x0, int y0, int x1, int y1, int x2, int y2, uint32_t color);
void ui_check(struct surface *s, int cx, int cy, int r, uint32_t color);
void ui_folder(struct surface *s, int x, int y, int size);
void ui_file(struct surface *s, int x, int y, int size);
void ui_title(struct surface *s, int x, int y, const char *text);
void ui_text_fit(struct surface *s, int x, int y, int max_w, const char *text, uint32_t c);
void ui_text_wrap(struct surface *s, int x, int y, int max_w, const char *text, uint32_t c, int lines);
int ui_hit(int px, int py, int x, int y, int w, int h);
