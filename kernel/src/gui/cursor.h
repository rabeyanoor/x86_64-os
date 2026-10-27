#pragma once

#include <stdint.h>

void cursor_init(int64_t x, int64_t y);
void cursor_move(int64_t dx, int64_t dy);
int64_t cursor_x(void);
int64_t cursor_y(void);
void cursor_hide(void);
void cursor_show(void);
