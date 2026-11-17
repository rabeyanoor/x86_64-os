#include <drivers/timer.h>
#include <arch/idt.h>
#include <arch/io.h>

#define PIT_BASE_HZ 1193182

static volatile uint64_t ticks;
static uint64_t tsc_base, tsc_per_tick, tick_base;

__attribute__((weak)) void sched_tick(struct regs *r) { (void)r; }

static void pit_irq(struct regs *r) {
    sched_tick(r);
}

void pit_count(void) {
    ticks++;
}

void pit_init(void) {
    uint16_t divisor = PIT_BASE_HZ / PIT_HZ;
    outb(0x43, 0x36);
    outb(0x40, divisor & 0xFF);
    outb(0x40, divisor >> 8);
    irq_register(0, pit_irq);
}

static uint64_t rdtsc(void) {
    uint32_t lo, hi;
    asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return (uint64_t)hi << 32 | lo;
}

void pit_wait(int n) {
    uint64_t start = ticks;
    while (ticks - start < (uint64_t)n)
        asm volatile ("pause");
}

void timer_use_tsc(void) {
    uint64_t start = ticks;
    while (ticks == start)
        asm volatile ("pause");
    uint64_t t0 = rdtsc(), k0 = ticks;
    pit_wait(50);
    uint64_t per = (rdtsc() - t0) / (ticks - k0);
    if (!per)
        return;
    tick_base = ticks;
    tsc_base = rdtsc();
    asm volatile ("" ::: "memory");
    tsc_per_tick = per;
}

uint64_t pit_ticks(void) {
    if (tsc_per_tick)
        return tick_base + (rdtsc() - tsc_base) / tsc_per_tick;
    return ticks;
}

uint64_t uptime_ms(void) {
    return pit_ticks() * (1000 / PIT_HZ);
}
