#pragma once

#include <stdint.h>

void tty_init(void);
struct process;
int tty_getpgrp(void);
void tty_set_echo(int on);
int tty_setpgrp(int pgid);
void tty_session_exit(struct process *p);
void tty_input(char c);
void tty_key(int key);
int64_t tty_read(char *buf, uint64_t n);
int tty_readable(void);
int64_t tty_write(const char *buf, uint64_t n);
