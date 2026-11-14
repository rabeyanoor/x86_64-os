#include <stdint.h>
#include <kernel/printk.h>
#include <lib/printf.h>
#include <drivers/serial.h>
#include <gui/console.h>
#include <arch/io.h>

#define LOG_SIZE 16384

static char log_ring[LOG_SIZE];
static uint64_t log_total;

static void put_screen(void *ctx, char c) {
    (void)ctx;
    log_ring[log_total++ % LOG_SIZE] = c;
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

uint64_t klog_copy(char *out, uint64_t size) {
    uint64_t flags = irq_save();
    uint64_t have = log_total < LOG_SIZE ? log_total : LOG_SIZE;
    if (have > size)
        have = size;
    uint64_t start = log_total - have;
    for (uint64_t i = 0; i < have; i++)
        out[i] = log_ring[(start + i) % LOG_SIZE];
    irq_restore(flags);
    return have;
}
