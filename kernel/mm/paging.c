#include <mm/vmm.h>
#include <mm/pmm.h>
#include <arch/io.h>
#include <kernel/printk.h>
#include <lib/string.h>
#include <sync/spinlock.h>

extern uint64_t *kernel_pml4;
extern spinlock_t vmm_lock;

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

uint64_t *vmm_walk(uint64_t *pml4, uint64_t virt, bool create, uint64_t flags) {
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
    uint64_t f = spin_lock_irqsave(&vmm_lock);
    uint64_t *pte = vmm_walk(pml4, virt, true, flags);
    if (pte)
        *pte = (phys & PTE_ADDR) | flags | PTE_PRESENT;
    spin_unlock_irqrestore(&vmm_lock, f);
    if (pte)
        invlpg(virt);
    return pte != 0;
}

uint64_t vmm_translate(uint64_t *pml4, uint64_t virt) {
    uint64_t *pte = vmm_walk(pml4, virt, false, 0);
    if (!pte || !(*pte & PTE_PRESENT))
        return 0;
    return (*pte & PTE_ADDR) | (virt & 0xFFF);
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
        if (level == 1) {
            if (src[i] & (PTE_WRITE | PTE_COW))
                src[i] = (src[i] & ~PTE_WRITE) | PTE_COW;
            dst[i] = src[i];
            pmm_ref(src[i] & PTE_ADDR);
            continue;
        }
        uint64_t phys = pmm_alloc();
        if (!phys)
            return -1;
        dst[i] = phys | (src[i] & ~PTE_ADDR);
        if (clone_level(PHYS_TO_VIRT(phys), PHYS_TO_VIRT(src[i] & PTE_ADDR), level - 1))
            return -1;
    }
    return 0;
}

uint64_t *vmm_clone_space(uint64_t *src) {
    uint64_t *pml4 = vmm_new_space();
    if (!pml4)
        return 0;
    uint64_t f = spin_lock_irqsave(&vmm_lock);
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
    spin_unlock_irqrestore(&vmm_lock, f);
    asm volatile ("mov %%cr3, %%rax; mov %%rax, %%cr3" : : : "rax", "memory");
    if (bad) {
        vmm_free_space(pml4);
        return 0;
    }
    return pml4;
}

uint64_t vmm_user_pages(uint64_t *pml4) {
    uint64_t n = 0;
    for (int i = 0; i < 256; i++) {
        if (!(pml4[i] & PTE_PRESENT))
            continue;
        uint64_t *pdpt = PHYS_TO_VIRT(pml4[i] & PTE_ADDR);
        for (int j = 0; j < 512; j++) {
            if (!(pdpt[j] & PTE_PRESENT))
                continue;
            uint64_t *pd = PHYS_TO_VIRT(pdpt[j] & PTE_ADDR);
            for (int k = 0; k < 512; k++) {
                if (!(pd[k] & PTE_PRESENT))
                    continue;
                uint64_t *pt = PHYS_TO_VIRT(pd[k] & PTE_ADDR);
                for (int l = 0; l < 512; l++)
                    if (pt[l] & PTE_PRESENT)
                        n++;
            }
        }
    }
    return n;
}

int vmm_user_access(uint64_t *pml4, uint64_t virt, int write) {
    if (virt >= USER_TOP)
        return 0;
    uint64_t *pte = vmm_walk(pml4, virt, false, 0);
    if (!pte || !(*pte & PTE_PRESENT) || !(*pte & PTE_USER))
        return 0;
    return !write || (*pte & PTE_WRITE);
}

int map_page(uintptr_t virtual_addr, uintptr_t physical_addr) {
    return vmm_map(virtual_addr, physical_addr, PTE_WRITE | PTE_NX) ? 0 : -1;
}

int vmm_kernel_writable(uint64_t virt) {
    uint64_t *t = kernel_pml4;
    int shifts[4] = { 39, 30, 21, 12 };
    for (int level = 0; level < 4; level++) {
        uint64_t e = t[(virt >> shifts[level]) & 0x1FF];
        if (!(e & PTE_PRESENT))
            return -1;
        if (!(e & PTE_WRITE))
            return 0;
        if (level == 3 || (level > 0 && (e & PTE_HUGE)))
            return 1;
        t = PHYS_TO_VIRT(e & PTE_ADDR);
    }
    return 1;
}
