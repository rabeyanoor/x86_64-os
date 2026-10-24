#include <mm/vmm.h>
#include <mm/pmm.h>
#include <arch/x86_64/io.h>
#include <lib/kprintf.h>
#include <proc/spinlock.h>

static uint64_t *kernel_pml4;
static spinlock_t lock;

void vmm_init(void) {
    kernel_pml4 = PHYS_TO_VIRT(read_cr3() & PTE_ADDR);
    kprintf("vmm: PML4 at %lx\n", read_cr3() & PTE_ADDR);
}

uint64_t *vmm_kernel_pml4(void) {
    return kernel_pml4;
}

static uint64_t *next_table(uint64_t *table, uint64_t index, bool create, uint64_t flags) {
    uint64_t e = table[index];
    if (e & PTE_PRESENT) {
        if (e & PTE_HUGE)
            panic("vmm: address falls inside a huge page");
        if (flags & PTE_USER)
            table[index] |= PTE_USER;
        return PHYS_TO_VIRT(e & PTE_ADDR);
    }
    if (!create)
        return 0;
    uint64_t phys = pmm_alloc();
    if (!phys)
        return 0;
    table[index] = phys | PTE_PRESENT | PTE_WRITE | (flags & PTE_USER);
    return PHYS_TO_VIRT(phys);
}

static uint64_t *walk(uint64_t virt, bool create, uint64_t flags) {
    uint64_t *t = kernel_pml4;
    t = next_table(t, (virt >> 39) & 0x1FF, create, flags);
    if (!t) return 0;
    t = next_table(t, (virt >> 30) & 0x1FF, create, flags);
    if (!t) return 0;
    t = next_table(t, (virt >> 21) & 0x1FF, create, flags);
    if (!t) return 0;
    return &t[(virt >> 12) & 0x1FF];
}

bool vmm_map(uint64_t virt, uint64_t phys, uint64_t flags) {
    uint64_t f = spin_lock_irqsave(&lock);
    uint64_t *pte = walk(virt, true, flags);
    if (pte)
        *pte = (phys & PTE_ADDR) | flags | PTE_PRESENT;
    spin_unlock_irqrestore(&lock, f);
    if (pte)
        invlpg(virt);
    return pte != 0;
}

uint64_t vmm_unmap(uint64_t virt) {
    uint64_t f = spin_lock_irqsave(&lock);
    uint64_t *pte = walk(virt, false, 0);
    uint64_t phys = 0;
    if (pte && (*pte & PTE_PRESENT)) {
        phys = *pte & PTE_ADDR;
        *pte = 0;
    }
    spin_unlock_irqrestore(&lock, f);
    invlpg(virt);
    return phys;
}

uint64_t vmm_virt_to_phys(uint64_t virt) {
    uint64_t *pte = walk(virt, false, 0);
    if (!pte || !(*pte & PTE_PRESENT))
        return 0;
    return (*pte & PTE_ADDR) | (virt & 0xFFF);
}
