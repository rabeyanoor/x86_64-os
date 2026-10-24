#include <arch/x86_64/lapic.h>
#include <mm/vmm.h>
#include <lib/kprintf.h>

#define LAPIC_VIRT     0xFFFFB00000000000UL
#define IA32_APIC_BASE 0x1B

#define LAPIC_SVR  0x0F0
#define LAPIC_LVT0 0x350
#define LAPIC_LVT1 0x360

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

    lapic_write(LAPIC_SVR, lapic_read(LAPIC_SVR) | 0x100 | 0xFF);
    lapic_write(LAPIC_LVT0, 0x700);
    lapic_write(LAPIC_LVT1, 0x400);
    kprintf("lapic: at %lx, LINT0 passes PIC interrupts\n", phys);
}
