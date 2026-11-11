#pragma once

#include <stdint.h>

#define FPU_STATE_SIZE 512

void fpu_init(void);
void cpu_init(void);
void cpu_brand(char *out, int size);
int cpu_has_smep(void);
void *fpu_alloc_state(void);
void fpu_free_state(void *state);
void fpu_copy_current(void *state);

static inline void fpu_save(void *state) {
    asm volatile ("fxsave64 (%0)" : : "r"(state) : "memory");
}

static inline void fpu_restore(void *state) {
    asm volatile ("fxrstor64 (%0)" : : "r"(state) : "memory");
}
