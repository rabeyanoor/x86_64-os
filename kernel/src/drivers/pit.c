#include <drivers/pit.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/io.h>

#define PIT_BASE_HZ 1193182

static volatile uint64_t ticks;

__attribute__((weak)) void sched_tick(struct regs *r) { (void)r; }

static void pit_irq(struct regs *r) {
    ticks++;
    sched_tick(r);
}

void pit_init(void) {
    uint16_t divisor = PIT_BASE_HZ / PIT_HZ;
    outb(0x43, 0x36);
    outb(0x40, divisor & 0xFF);
    outb(0x40, divisor >> 8);
    irq_register(0, pit_irq);
}

uint64_t pit_ticks(void) {
    return ticks;
}

uint64_t uptime_ms(void) {
    return ticks * (1000 / PIT_HZ);
}
