#include <arch/lapic.h>
#include <arch/smp.h>
#include <mm/vmm.h>
#include <kernel/printk.h>

#define LAPIC_VIRT     0xFFFFB00000000000UL
#define IA32_APIC_BASE 0x1B

#define LAPIC_ID       0x020
#define LAPIC_EOI      0x0B0
#define LAPIC_SVR      0x0F0
#define LAPIC_ICR_LOW  0x300
#define LAPIC_ICR_HIGH 0x310
#define LAPIC_TIMER    0x320
#define LAPIC_LVT0     0x350
#define LAPIC_LVT1     0x360
#define LAPIC_INITIAL  0x380
#define LAPIC_CURRENT  0x390
#define LAPIC_DIVIDE   0x3E0

#define PTE_PCD (1UL << 4)

static volatile uint32_t *lapic;

static uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    asm volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static inline void lapic_write(uint32_t reg, uint32_t v) { lapic[reg / 4] = v; }
static inline uint32_t lapic_read(uint32_t reg) { return lapic[reg / 4]; }

void lapic_init(void) {
    uint64_t phys = rdmsr(IA32_APIC_BASE) & 0xFFFFF000UL;
    if (!vmm_map(LAPIC_VIRT, phys, PTE_WRITE | PTE_PCD | PTE_NX))
        panic("lapic: cannot map registers");
    lapic = (volatile uint32_t *)LAPIC_VIRT;

    lapic_write(LAPIC_SVR, lapic_read(LAPIC_SVR) | 0x100 | VECTOR_SPURIOUS);
    lapic_write(LAPIC_LVT0, 0x700);
    lapic_write(LAPIC_LVT1, 0x400);
    kprintf("[OK] Local APIC at %lx\n", phys);
}

void lapic_enable(void) {
    lapic_write(LAPIC_SVR, 0x100 | VECTOR_SPURIOUS);
    lapic_write(LAPIC_LVT0, 0x10000);
    lapic_write(LAPIC_LVT1, 0x400);
    lapic_write(LAPIC_TIMER, 0x10000);
}

uint32_t lapic_id(void) {
    return lapic_read(LAPIC_ID) >> 24;
}

void lapic_eoi(void) {
    lapic_write(LAPIC_EOI, 0);
}

uint32_t lapic_timer_calibrate(void (*wait_ms)(int ms), int ms) {
    lapic_write(LAPIC_DIVIDE, 0x3);
    lapic_write(LAPIC_TIMER, 0x10000);
    lapic_write(LAPIC_INITIAL, 0xFFFFFFFF);
    wait_ms(ms);
    uint32_t left = lapic_read(LAPIC_CURRENT);
    lapic_write(LAPIC_INITIAL, 0);
    return (0xFFFFFFFF - left) / (uint32_t)ms;
}

void lapic_timer_start(uint32_t count) {
    lapic_write(LAPIC_DIVIDE, 0x3);
    lapic_write(LAPIC_TIMER, VECTOR_APIC_TIMER | (1u << 17));
    lapic_write(LAPIC_INITIAL, count ? count : 1);
}

void lapic_send_ipi(uint32_t apic_id, uint8_t vector) {
    for (int i = 0; i < 100000 && (lapic_read(LAPIC_ICR_LOW) & (1u << 12)); i++)
        asm volatile ("pause");
    lapic_write(LAPIC_ICR_HIGH, apic_id << 24);
    lapic_write(LAPIC_ICR_LOW, vector | (1u << 14));
}
