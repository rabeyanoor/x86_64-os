#include <drivers/ps2.h>
#include <drivers/input.h>
#include <arch/idt.h>
#include <arch/io.h>

static uint8_t packet[3];
static int cycle;

static void mouse_write(uint8_t v) {
    ps2_wait_write();
    outb(PS2_CMD, 0xD4);
    ps2_wait_write();
    outb(PS2_DATA, v);
    ps2_wait_read();
    inb(PS2_DATA);
}

void ps2_mouse_byte(uint8_t b) {
    if (cycle == 0 && (!(b & 0x08) || b == 0xFA))
        return;
    packet[cycle++] = b;
    if (cycle < 3)
        return;
    cycle = 0;
    if (packet[0] & 0xC0)
        return;

    int16_t dx = packet[1] - ((packet[0] << 4) & 0x100);
    int16_t dy = packet[2] - ((packet[0] << 3) & 0x100);
    struct input_event ev = {
        .type = INPUT_MOUSE,
        .dx = dx,
        .dy = -dy,
        .buttons = packet[0] & 7,
    };
    input_push(&ev);
}

static void mouse_irq(struct regs *r) {
    (void)r;
    ps2_mouse_byte(inb(PS2_DATA));
}

void mouse_init(void) {
    uint64_t flags = irq_save();

    ps2_wait_write();
    outb(PS2_CMD, 0xA8);

    ps2_wait_write();
    outb(PS2_CMD, 0x20);
    ps2_wait_read();
    uint8_t config = inb(PS2_DATA) | 0x02;
    config &= ~0x20;
    ps2_wait_write();
    outb(PS2_CMD, 0x60);
    ps2_wait_write();
    outb(PS2_DATA, config);

    mouse_write(0xF6);
    mouse_write(0xF4);
    for (int i = 0; i < 8 && (inb(PS2_STATUS) & 1); i++)
        inb(PS2_DATA);

    irq_register(12, mouse_irq);
    irq_restore(flags);
}
