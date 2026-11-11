#pragma once

#include <gui/graphics.h>

void taskbar_draw(struct surface *back);
int taskbar_click(struct surface *back, int x, int y);
void menu_draw(struct surface *back, int mx, int my);
int menu_is_open(void);
void menu_close(void);
int menu_click(struct surface *back, int x, int y);
int taskbar_clock_changed(void);
int taskbar_desktop_at(struct surface *back, int x);
