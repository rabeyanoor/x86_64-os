#include <drivers/serial.h>
#include <arch/x86_64/io.h>

#define COM1 0x3F8

static bool serial_ok;

bool serial_init(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x03);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x1E);
    outb(COM1 + 0, 0xAE);
    if (inb(COM1 + 0) != 0xAE)
        return serial_ok = false;
    outb(COM1 + 4, 0x0F);
    return serial_ok = true;
}

void serial_putc(char c) {
    if (!serial_ok)
        return;
    if (c == '\n')
        serial_putc('\r');
    while ((inb(COM1 + 5) & 0x20) == 0)
        ;
    outb(COM1, (uint8_t)c);
}

void serial_write(const char *s) {
    while (*s)
        serial_putc(*s++);
}
