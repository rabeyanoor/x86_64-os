#include <mm/vmm.h>
#include <mm/pmm.h>
#include <arch/x86_64/io.h>
#include <lib/kprintf.h>
#include <lib/string.h>
#include <proc/spinlock.h>

static uint64_t *kernel_pml4;
static spinlock_t lock;

void vmm_init(void) {
    kernel_pml4 = PHYS_TO_VIRT(read_cr3() & PTE_ADDR);
    for (int i = 256; i < 512; i++) {
        if (!(kernel_pml4[i] & PTE_PRESENT)) {
            uint64_t phys = pmm_alloc();
            if (!phys)
                panic("vmm: out of memory");
            kernel_pml4[i] = phys | PTE_PRESENT | PTE_WRITE;
        }
    }
    kprintf("[OK] Paging: 4-level, kernel PML4 at %lx\n", read_cr3() & PTE_ADDR);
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

static uint64_t *walk(uint64_t *pml4, uint64_t virt, bool create, uint64_t flags) {
    uint64_t *t = pml4;
    t = next_table(t, (virt >> 39) & 0x1FF, create, flags);
    if (!t) return 0;
    t = next_table(t, (virt >> 30) & 0x1FF, create, flags);
    if (!t) return 0;
    t = next_table(t, (virt >> 21) & 0x1FF, create, flags);
    if (!t) return 0;
    return &t[(virt >> 12) & 0x1FF];
}

bool vmm_map_in(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags) {
    uint64_t f = spin_lock_irqsave(&lock);
    uint64_t *pte = walk(pml4, virt, true, flags);
    if (pte)
        *pte = (phys & PTE_ADDR) | flags | PTE_PRESENT;
    spin_unlock_irqrestore(&lock, f);
    if (pte)
        invlpg(virt);
    return pte != 0;
}

bool vmm_map(uint64_t virt, uint64_t phys, uint64_t flags) {
    return vmm_map_in(kernel_pml4, virt, phys, flags);
}

uint64_t vmm_unmap(uint64_t virt) {
    uint64_t f = spin_lock_irqsave(&lock);
    uint64_t *pte = walk(kernel_pml4, virt, false, 0);
    uint64_t phys = 0;
    if (pte && (*pte & PTE_PRESENT)) {
        phys = *pte & PTE_ADDR;
        *pte = 0;
    }
    spin_unlock_irqrestore(&lock, f);
    invlpg(virt);
    return phys;
}

uint64_t vmm_translate(uint64_t *pml4, uint64_t virt) {
    uint64_t *pte = walk(pml4, virt, false, 0);
    if (!pte || !(*pte & PTE_PRESENT))
        return 0;
    return (*pte & PTE_ADDR) | (virt & 0xFFF);
}

uint64_t vmm_virt_to_phys(uint64_t virt) {
    return vmm_translate(kernel_pml4, virt);
}

uint64_t *vmm_new_space(void) {
    uint64_t phys = pmm_alloc();
    if (!phys)
        return 0;
    uint64_t *pml4 = PHYS_TO_VIRT(phys);
    for (int i = 256; i < 512; i++)
        pml4[i] = kernel_pml4[i];
    return pml4;
}

static void free_level(uint64_t *table, int level) {
    for (int i = 0; i < 512; i++) {
        if (!(table[i] & PTE_PRESENT))
            continue;
        uint64_t phys = table[i] & PTE_ADDR;
        if (level > 1)
            free_level(PHYS_TO_VIRT(phys), level - 1);
        pmm_free(phys);
    }
}

void vmm_free_space(uint64_t *pml4) {
    for (int i = 0; i < 256; i++) {
        if (pml4[i] & PTE_PRESENT) {
            uint64_t phys = pml4[i] & PTE_ADDR;
            free_level(PHYS_TO_VIRT(phys), 3);
            pmm_free(phys);
        }
    }
    pmm_free(VIRT_TO_PHYS(pml4));
}

void vmm_switch(uint64_t *pml4) {
    uint64_t phys = VIRT_TO_PHYS(pml4);
    if ((read_cr3() & PTE_ADDR) != phys)
        asm volatile ("mov %0, %%cr3" : : "r"(phys) : "memory");
}

static int clone_level(uint64_t *dst, uint64_t *src, int level) {
    for (int i = 0; i < 512; i++) {
        if (!(src[i] & PTE_PRESENT))
            continue;
        uint64_t phys = pmm_alloc();
        if (!phys)
            return -1;
        dst[i] = phys | (src[i] & ~PTE_ADDR);
        if (level > 1) {
            if (clone_level(PHYS_TO_VIRT(phys), PHYS_TO_VIRT(src[i] & PTE_ADDR), level - 1))
                return -1;
        } else {
            memcpy(PHYS_TO_VIRT(phys), PHYS_TO_VIRT(src[i] & PTE_ADDR), PAGE_SIZE);
        }
    }
    return 0;
}

uint64_t *vmm_clone_space(uint64_t *src) {
    uint64_t *pml4 = vmm_new_space();
    if (!pml4)
        return 0;
    uint64_t f = spin_lock_irqsave(&lock);
    int bad = 0;
    for (int i = 0; i < 256 && !bad; i++) {
        if (!(src[i] & PTE_PRESENT))
            continue;
        uint64_t phys = pmm_alloc();
        if (!phys) {
            bad = 1;
            break;
        }
        pml4[i] = phys | (src[i] & ~PTE_ADDR);
        bad = clone_level(PHYS_TO_VIRT(phys), PHYS_TO_VIRT(src[i] & PTE_ADDR), 3);
    }
    spin_unlock_irqrestore(&lock, f);
    if (bad) {
        vmm_free_space(pml4);
        return 0;
    }
    return pml4;
}
