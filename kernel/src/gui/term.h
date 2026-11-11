#pragma once

struct window *term_create(int x, int y, int cols, int rows);
void term_console_putc(char c);
