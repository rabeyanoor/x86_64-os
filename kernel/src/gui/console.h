#pragma once

#include <stdint.h>

#define FONT_W 8
#define FONT_H 16

void console_init(uint32_t fg, uint32_t bg);
extern void (*console_hook)(char c);

void console_putc(char c);
void console_write(const char *s);
void console_set_color(uint32_t fg, uint32_t bg);
void console_draw_char(int64_t x, int64_t y, char c, uint32_t fg, uint32_t bg);
