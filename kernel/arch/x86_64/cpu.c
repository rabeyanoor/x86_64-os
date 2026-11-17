#include <arch/cpu.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <kernel/printk.h>

static uint8_t clean_state[FPU_STATE_SIZE] __attribute__((aligned(16)));

static void fpu_enable(void) {
    uint64_t cr0, cr4;
    asm volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(1UL << 2);
    cr0 |= (1UL << 1) | (1UL << 5);
    cr0 &= ~(1UL << 3);
    asm volatile ("mov %0, %%cr0" : : "r"(cr0));
    asm volatile ("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1UL << 9) | (1UL << 10);
    asm volatile ("mov %0, %%cr4" : : "r"(cr4));
    asm volatile ("fninit");
    uint32_t mxcsr = 0x1F80;
    asm volatile ("ldmxcsr %0" : : "m"(mxcsr));
}

void fpu_init(void) {
    fpu_enable();
    fpu_save(clean_state);
    kprintf("[OK] FPU and SSE enabled\n");
}

void *fpu_alloc_state(void) {
    uint8_t *raw = kmalloc(FPU_STATE_SIZE + 16);
    if (!raw)
        return 0;
    uint8_t *state = (uint8_t *)(((uint64_t)raw + 16) & ~0xFUL);
    state[-1] = (uint8_t)(state - raw);
    memcpy(state, clean_state, FPU_STATE_SIZE);
    return state;
}

void fpu_free_state(void *state) {
    if (!state)
        return;
    uint8_t *s = state;
    kfree(s - s[-1]);
}

static void cpuid(uint32_t leaf, uint32_t sub, uint32_t r[4]) {
    asm volatile ("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}

void cpu_brand(char *out, int size) {
    uint32_t r[4];
    cpuid(0x80000000, 0, r);
    if (r[0] < 0x80000004) {
        strncpy(out, "Unknown x86_64 CPU", size - 1);
        out[size - 1] = 0;
        return;
    }
    char brand[49];
    for (uint32_t i = 0; i < 3; i++) {
        cpuid(0x80000002 + i, 0, r);
        memcpy(brand + i * 16, r, 16);
    }
    brand[48] = 0;
    char *b = brand;
    while (*b == ' ')
        b++;
    strncpy(out, b, size - 1);
    out[size - 1] = 0;
}

static int smep;

void cpu_protection(struct cpu_protection *out) {
    uint64_t cr0, cr4;
    uint32_t lo, hi;
    asm volatile ("mov %%cr0, %0" : "=r"(cr0));
    asm volatile ("mov %%cr4, %0" : "=r"(cr4));
    asm volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080u));
    out->write_protect = (cr0 >> 16) & 1;
    out->smep = (cr4 >> 20) & 1;
    out->nx = (lo >> 11) & 1;
#if defined(__SSP_STRONG__) || defined(__SSP_ALL__) || defined(__SSP__)
    out->stack_protector = 1;
#else
    out->stack_protector = 0;
#endif
}

static void protect(void) {
    uint64_t cr0;
    asm volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 1UL << 16;
    asm volatile ("mov %0, %%cr0" : : "r"(cr0));
}

void cpu_ap_init(void) {
    protect();
    if (smep) {
        uint64_t cr4;
        asm volatile ("mov %%cr4, %0" : "=r"(cr4));
        cr4 |= 1UL << 20;
        asm volatile ("mov %0, %%cr4" : : "r"(cr4));
    }
    fpu_enable();
}

void cpu_init(void) {
    uint64_t cr4;
    protect();
    uint32_t r[4];
    cpuid(0, 0, r);
    if (r[0] >= 7) {
        cpuid(7, 0, r);
        if (r[1] & (1u << 7)) {
            asm volatile ("mov %%cr4, %0" : "=r"(cr4));
            cr4 |= 1UL << 20;
            asm volatile ("mov %0, %%cr4" : : "r"(cr4));
            smep = 1;
        }
    }
    fpu_init();
    char brand[64];
    cpu_brand(brand, sizeof brand);
    kprintf("[OK] CPU: %s, write protection on%s\n", brand, smep ? ", SMEP on" : "");
}
