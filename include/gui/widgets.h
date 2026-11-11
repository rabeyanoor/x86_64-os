#pragma once

#include <stdint.h>
#include <gui/graphics.h>

int widget_inside(int px, int py, int x, int y, int w, int h);
void widget_button(struct surface *s, int x, int y, int w, int h, const char *label, uint32_t bg, int active);
void widget_bar(struct surface *s, int x, int y, int w, int h, uint64_t value, uint64_t max, uint32_t color);
void widget_graph(struct surface *s, int x, int y, int w, int h, const uint8_t *samples, int count, uint32_t color);
void widget_label(struct surface *s, int x, int y, const char *text, uint32_t color);
