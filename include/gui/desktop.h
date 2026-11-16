#pragma once

#include <gui/graphics.h>

void desktop_init(int w, int h);
void desktop_redraw(void);
void desktop_draw(struct surface *back);
void desktop_draw_rows(struct surface *back, int y0, int y1);
int desktop_click(int x, int y);
const struct surface *desktop_wallpaper(void);
