#include <drivers/ps2.h>
#include <drivers/input.h>
#include <arch/idt.h>
#include <arch/io.h>

static const char normal[128] = {
    0, KEY_ESC, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0, 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0, '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
    '*', 0, ' ',
};

static const char shifted[128] = {
    0, KEY_ESC, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n',
    0, 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
    0, '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0,
    '*', 0, ' ',
};

static bool shift, caps, extended, ctrl;

void ps2_wait_write(void) {
    for (int i = 0; i < 100000 && (inb(PS2_STATUS) & 2); i++)
        ;
}

void ps2_wait_read(void) {
    for (int i = 0; i < 100000 && !(inb(PS2_STATUS) & 1); i++)
        ;
}

static uint16_t translate(uint8_t code) {
    if (extended) {
        switch (code) {
        case 0x48: return KEY_UP;
        case 0x50: return KEY_DOWN;
        case 0x4B: return KEY_LEFT;
        case 0x4D: return KEY_RIGHT;
        case 0x49: return KEY_PGUP;
        case 0x51: return KEY_PGDN;
        case 0x47: return KEY_HOME;
        case 0x4F: return KEY_END;
        case 0x53: return KEY_DELETE;
        case 0x1D: return KEY_CTRL;
        case 0x38: return KEY_ALT;
        case 0x37: return KEY_PRINT;
        case 0x1C: return '\n';
        default: return 0;
        }
    }
    switch (code) {
    case 0x1D: return KEY_CTRL;
    case 0x38: return KEY_ALT;
    case 0x2A: case 0x36: return KEY_SHIFT;
    case 0x3B: return KEY_F1;
    case 0x3C: return KEY_F2;
    case 0x3D: return KEY_F3;
    case 0x3E: return KEY_F4;
    case 0x3F: return KEY_F5;
    case 0x40: return KEY_F6;
    case 0x41: return KEY_F7;
    case 0x42: return KEY_F8;
    case 0x43: return KEY_F9;
    case 0x44: return KEY_F10;
    }
    char c = shift ? shifted[code] : normal[code];
    if (caps && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')))
        c ^= 0x20;
    if (ctrl && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')))
        c &= 0x1F;
    return (uint8_t)c;
}

static void keyboard_irq(struct regs *r) {
    (void)r;
    uint8_t st = inb(PS2_STATUS);
    if (!(st & 1))
        return;
    uint8_t sc = inb(PS2_DATA);
    if (st & 0x20) {
        ps2_mouse_byte(sc);
        return;
    }
    if (sc == 0xE0) {
        extended = true;
        return;
    }
    bool released = sc & 0x80;
    uint8_t code = sc & 0x7F;

    if (!extended && (code == 0x2A || code == 0x36))
        shift = !released;
    if (code == 0x1D)
        ctrl = !released;
    if (!extended && code == 0x3A && !released)
        caps = !caps;

    struct input_event ev = {
        .type = INPUT_KEY,
        .key = translate(code),
        .scancode = code,
        .pressed = !released,
    };
    extended = false;
    if (ev.key)
        input_push(&ev);
}

int ps2_present(void) {
    return inb(PS2_STATUS) != 0xFF;
}

void keyboard_init(void) {
    for (int i = 0; i < 64 && (inb(PS2_STATUS) & 1); i++)
        inb(PS2_DATA);
    irq_register(1, keyboard_irq);
}
