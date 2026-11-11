#pragma once

#include <gui/graphics.h>

__attribute__((format(printf, 1, 2))) void notify(const char *fmt, ...);
void notification_draw(struct surface *back);
int notification_tick(void);
