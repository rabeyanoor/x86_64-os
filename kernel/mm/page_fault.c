#include <mm/page_fault.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <mm/mmap.h>
#include <process/process.h>
#include <arch/io.h>
#include <lib/string.h>

static uint64_t handled;

static int lazy_region(struct process *p, uint64_t page) {
    uint64_t heap_end = (p->brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (page >= p->heap_start && page < heap_end)
        return 1;
    return page >= STACK_TOP - STACK_MAX && page < STACK_TOP;
}

int page_fault_populate(struct process *p, uint64_t addr) {
    uint64_t page = addr & ~(PAGE_SIZE - 1);
    if (!p || page >= USER_TOP || vmm_translate(p->pml4, page))
        return 0;
    uint64_t flags = PTE_USER | PTE_WRITE | PTE_NX;
    struct vma *v = mm_find(p, page);
    if (v) {
        if (v->prot == PROT_NONE)
            return 0;
        flags = mm_page_flags(v);
    } else if (!lazy_region(p, page)) {
        return 0;
    }
    uint64_t phys = pmm_alloc();
    if (!phys)
        return 0;
    if (!vmm_map_in(p->pml4, page, phys, flags)) {
        pmm_free(phys);
        return 0;
    }
    handled++;
    return 1;
}

static uint64_t cow_copies;

int page_fault_cow(struct process *p, uint64_t addr) {
    if (!p || addr >= USER_TOP)
        return 0;
    struct vma *v = mm_find(p, addr);
    if (v && !(v->prot & PROT_WRITE))
        return 0;
    uint64_t page = addr & ~(PAGE_SIZE - 1);
    uint64_t flags = irq_save();
    uint64_t *pte = vmm_walk(p->pml4, page, false, 0);
    int done = 0;
    if (pte && (*pte & PTE_PRESENT) && (*pte & PTE_COW) && (*pte & PTE_USER)) {
        uint64_t old = *pte & PTE_ADDR;
        if (pmm_refcount(old) == 1) {
            *pte = (*pte | PTE_WRITE) & ~PTE_COW;
            done = 1;
        } else {
            uint64_t fresh = pmm_alloc();
            if (fresh) {
                memcpy(PHYS_TO_VIRT(fresh), PHYS_TO_VIRT(old), PAGE_SIZE);
                *pte = fresh | ((*pte & ~PTE_ADDR & ~PTE_COW) | PTE_WRITE);
                pmm_free(old);
                cow_copies++;
                done = 1;
            }
        }
        if (done)
            invlpg(page);
    }
    irq_restore(flags);
    return done;
}

uint64_t page_fault_cow_copies(void) {
    return cow_copies;
}

int page_fault_handle(struct regs *r, uint64_t addr) {
    if (!(r->cs & 3))
        return 0;
    if ((r->error & 1) && (r->error & 2))
        return page_fault_cow(process_current(), addr);
    if (r->error & 1)
        return 0;
    return page_fault_populate(process_current(), addr);
}

uint64_t page_faults_handled(void) {
    return handled;
}
