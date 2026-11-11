#pragma once

#include <gui/graphics.h>

void desktop_init(int w, int h);
void desktop_redraw(void);
void desktop_draw(struct surface *back);
int desktop_click(int x, int y);
