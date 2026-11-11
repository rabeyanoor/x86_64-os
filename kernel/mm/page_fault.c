#include <mm/page_fault.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <process/process.h>

static uint64_t handled;

static int lazy_region(struct process *p, uint64_t page) {
    uint64_t heap_end = (p->brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (page >= p->heap_start && page < heap_end)
        return 1;
    return page >= STACK_TOP - STACK_MAX && page < STACK_TOP;
}

int page_fault_populate(struct process *p, uint64_t addr) {
    uint64_t page = addr & ~(PAGE_SIZE - 1);
    if (!p || !lazy_region(p, page) || vmm_translate(p->pml4, page))
        return 0;
    uint64_t phys = pmm_alloc();
    if (!phys)
        return 0;
    if (!vmm_map_in(p->pml4, page, phys, PTE_USER | PTE_WRITE | PTE_NX)) {
        pmm_free(phys);
        return 0;
    }
    handled++;
    return 1;
}

int page_fault_handle(struct regs *r, uint64_t addr) {
    if (!(r->cs & 3) || (r->error & 1))
        return 0;
    return page_fault_populate(process_current(), addr);
}

uint64_t page_faults_handled(void) {
    return handled;
}
