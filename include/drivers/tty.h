#pragma once

#include <stdint.h>

void tty_init(void);
void tty_set_foreground(int pid, int caller);
void tty_input(char c);
int64_t tty_read(char *buf, uint64_t n);
int tty_readable(void);
int64_t tty_write(const char *buf, uint64_t n);
