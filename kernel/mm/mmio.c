#include <mm/mmio.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <arch/io.h>

#define MMIO_BASE  0xFFFFA00080000000UL
#define MMIO_LIMIT 0xFFFFA000C0000000UL
#define PTE_PWT    (1UL << 3)
#define PTE_PCD    (1UL << 4)

static uint64_t next = MMIO_BASE;

volatile void *mmio_map(uint64_t phys, uint64_t size) {
    uint64_t start = phys & ~(uint64_t)(PAGE_SIZE - 1);
    uint64_t pages = (phys + size - start + PAGE_SIZE - 1) / PAGE_SIZE;
    uint64_t flags = irq_save();
    uint64_t virt = next;
    if (virt + pages * PAGE_SIZE > MMIO_LIMIT) {
        irq_restore(flags);
        return 0;
    }
    next += (pages + 1) * PAGE_SIZE;
    irq_restore(flags);
    for (uint64_t i = 0; i < pages; i++)
        if (!vmm_map(virt + i * PAGE_SIZE, start + i * PAGE_SIZE, PTE_WRITE | PTE_NX | PTE_PCD | PTE_PWT))
            return 0;
    return (volatile void *)(virt + (phys - start));
}
