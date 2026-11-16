#pragma once

#include <gui/graphics.h>

#define OVERVIEW_OUTSIDE  -1
#define OVERVIEW_ADD_TILE -2

void overview_draw(struct surface *back, int mx, int my);
int overview_click(struct surface *back, int x, int y);
