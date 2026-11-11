#include <stdint.h>
#include <kernel/printk.h>
#include <lib/printf.h>
#include <drivers/serial.h>
#include <gui/console.h>
#include <arch/io.h>

static void put_screen(void *ctx, char c) {
    (void)ctx;
    serial_putc(c);
    console_putc(c);
}

void kvprintf(const char *fmt, va_list ap) {
    uint64_t flags = irq_save();
    kformat(put_screen, 0, fmt, ap);
    irq_restore(flags);
}

void kprintf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
}
