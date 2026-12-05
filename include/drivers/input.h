#pragma once

#include <stdint.h>
#include <stdbool.h>

enum input_type { INPUT_KEY, INPUT_MOUSE };

#define MOUSE_LEFT   1
#define MOUSE_RIGHT  2
#define MOUSE_MIDDLE 4

enum {
    KEY_ESC = 0x1B, KEY_BACKSPACE = '\b', KEY_ENTER = '\n', KEY_TAB = '\t',
    KEY_UP = 0x100, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
    KEY_CTRL, KEY_ALT, KEY_SHIFT, KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5,
    KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_PRINT,
    KEY_PGUP, KEY_PGDN, KEY_HOME, KEY_END, KEY_DELETE,
};

struct input_event {
    uint8_t type;
    uint16_t key;
    uint8_t scancode;
    bool pressed;
    int16_t dx, dy;
    uint8_t buttons;
    uint8_t absolute;
    uint16_t x, y;
    int8_t wheel;
};

void input_push(const struct input_event *ev);
bool input_pop(struct input_event *ev);
void input_wait(void);
