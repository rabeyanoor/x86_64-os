#pragma once

#include <stdint.h>
#include <gui/graphics.h>

void session_init(void);
int session_locked(void);
void session_lock(void);
uint32_t session_uid(void);
const char *session_name(void);
const char *session_home(void);
void login_draw(struct surface *s, int mx, int my);
void login_key(int key);
void login_click(struct surface *s, int x, int y);
