#pragma once

#include <stdint.h>

#define PS2_DATA   0x60
#define PS2_STATUS 0x64
#define PS2_CMD    0x64

void ps2_wait_write(void);
int ps2_present(void);
void ps2_wait_read(void);
void keyboard_init(void);
void mouse_init(void);
void ps2_mouse_byte(uint8_t b);
