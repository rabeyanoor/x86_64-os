#pragma once

#include <stdint.h>
#include <gui/graphics.h>

#define UI_BG      0x101630
#define UI_SIDE    0x0C1126
#define UI_CARD    0x18203E
#define UI_LINE    0x2A355E
#define UI_TEXT    0xE6ECFF
#define UI_DIM     0x8C98BE
#define UI_GOOD    0x4FC98A
#define UI_WARN    0xF0B43C
#define UI_BAD     0xE6505A

uint32_t ui_accent(void);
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
int ui_hit(int px, int py, int x, int y, int w, int h);
