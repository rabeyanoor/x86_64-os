#include <arch/x86_64/fpu.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <lib/kprintf.h>

static uint8_t clean_state[FPU_STATE_SIZE] __attribute__((aligned(16)));

void fpu_init(void) {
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

void fpu_copy_current(void *state) {
    fpu_save(state);
}
