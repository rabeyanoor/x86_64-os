#include <arch/gdt.h>
#include <arch/smp.h>
#include <lib/string.h>

#define MSR_GS_BASE        0xC0000101
#define MSR_KERNEL_GS_BASE 0xC0000102
#define FAULT_STACK_SIZE   4096

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static uint8_t bsp_fault_stack[FAULT_STACK_SIZE] __attribute__((aligned(16)));

extern void gdt_load(struct gdt_ptr *ptr, uint16_t code, uint16_t data);

static void wrmsr(uint32_t msr, uint64_t v) {
    asm volatile ("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)));
}

void cpu_local_init(struct cpu *c) {
    uint64_t *gdt = c->gdt;
    gdt[0] = 0;
    gdt[1] = 0x00AF9A000000FFFF;
    gdt[2] = 0x00CF92000000FFFF;
    gdt[3] = 0x00CFF2000000FFFF;
    gdt[4] = 0x00AFFA000000FFFF;

    memset(&c->tss, 0, sizeof c->tss);
    c->tss.iomap_base = sizeof c->tss;
    if (!c->fault_stack)
        c->fault_stack = bsp_fault_stack;
    c->tss.ist[0] = (uint64_t)(c->fault_stack + FAULT_STACK_SIZE);

    uint64_t base = (uint64_t)&c->tss;
    uint64_t limit = sizeof c->tss - 1;
    gdt[5] = (limit & 0xFFFF)
           | ((base & 0xFFFFFF) << 16)
           | (0x89ULL << 40)
           | (((limit >> 16) & 0xF) << 48)
           | (((base >> 24) & 0xFF) << 56);
    gdt[6] = base >> 32;

    struct gdt_ptr ptr = { sizeof c->gdt - 1, (uint64_t)gdt };
    gdt_load(&ptr, GDT_KERNEL_CODE, GDT_KERNEL_DATA);
    asm volatile ("ltr %0" : : "r"((uint16_t)GDT_TSS));
    c->self = c;
    wrmsr(MSR_GS_BASE, (uint64_t)c);
    wrmsr(MSR_KERNEL_GS_BASE, 0);
}

void gdt_init(void) {
    cpu_local_init(cpu_get(0));
}

void tss_set_kernel_stack(uint64_t rsp0) {
    this_cpu()->tss.rsp[0] = rsp0;
}
