#pragma once

#include <gui/graphics.h>
#include <drivers/rtc.h>

void clock_local(struct rtc_time *t, int *weekday);

void taskbar_draw(struct surface *back, int mx, int my);
void topbar_draw(struct surface *back, int mx, int my);
int taskbar_click(struct surface *back, int x, int y);
int taskbar_is_menu_button(struct surface *back, int x, int y);
void menu_draw(struct surface *back, int mx, int my);
int menu_is_open(void);
void menu_close(void);
int menu_click(struct surface *back, int x, int y);
void menu_key(int key);
int menu_inside(struct surface *back, int x, int y);
int taskbar_clock_changed(void);
int taskbar_desktop_at(struct surface *back, int x, int y);
