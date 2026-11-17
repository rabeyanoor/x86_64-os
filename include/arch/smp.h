#pragma once

#include <stdint.h>

#define MAX_CPUS 16

#define VECTOR_APIC_TIMER 48
#define VECTOR_WAKE       49
#define VECTOR_SPURIOUS   0xFF

struct thread;

struct tss {
    uint32_t reserved0;
    uint64_t rsp[3];
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} __attribute__((packed));

struct cpu {
    struct cpu *self;
    uint64_t kernel_rsp;
    uint64_t user_rsp;
    int index;
    uint32_t lapic_id;
    volatile int online;
    struct thread *current;
    struct thread *idle;
    struct thread *zombie;
    uint64_t busy_ticks, idle_ticks;
    uint64_t gdt[7];
    struct tss tss;
    uint8_t *fault_stack;
};

static inline struct cpu *this_cpu(void) {
    struct cpu *c;
    asm volatile ("mov %%gs:0, %0" : "=r"(c));
    return c;
}

void cpu_local_init(struct cpu *c);
struct cpu *cpu_get(int index);
int cpu_online_count(void);
void cpu_describe(char *out, int size);
void cpu_totals(uint64_t *busy, uint64_t *idle);
void smp_init(void);
void smp_kick(void);

void giant_lock(void);
void giant_unlock(void);
int giant_trylock(void);
int giant_held(void);
