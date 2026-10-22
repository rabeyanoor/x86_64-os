#include <arch/x86_64/gdt.h>
#include <lib/string.h>

struct tss {
    uint32_t reserved0;
    uint64_t rsp[3];
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} __attribute__((packed));

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static uint64_t gdt[7];
static struct tss tss;
static uint8_t df_stack[4096] __attribute__((aligned(16)));

extern void gdt_load(struct gdt_ptr *ptr, uint16_t code, uint16_t data);

void gdt_init(void) {
    gdt[0] = 0;
    gdt[1] = 0x00AF9A000000FFFF;
    gdt[2] = 0x00CF92000000FFFF;
    gdt[3] = 0x00CFF2000000FFFF;
    gdt[4] = 0x00AFFA000000FFFF;

    memset(&tss, 0, sizeof tss);
    tss.iomap_base = sizeof tss;
    tss.ist[0] = (uint64_t)(df_stack + sizeof df_stack);

    uint64_t base = (uint64_t)&tss;
    uint64_t limit = sizeof tss - 1;
    gdt[5] = (limit & 0xFFFF)
           | ((base & 0xFFFFFF) << 16)
           | (0x89ULL << 40)
           | (((limit >> 16) & 0xF) << 48)
           | (((base >> 24) & 0xFF) << 56);
    gdt[6] = base >> 32;

    struct gdt_ptr ptr = { sizeof gdt - 1, (uint64_t)gdt };
    gdt_load(&ptr, GDT_KERNEL_CODE, GDT_KERNEL_DATA);
    asm volatile ("ltr %0" : : "r"((uint16_t)GDT_TSS));
}

void tss_set_kernel_stack(uint64_t rsp0) {
    tss.rsp[0] = rsp0;
}
