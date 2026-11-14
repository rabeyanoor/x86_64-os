#include <mm/vmm.h>
#include <mm/pmm.h>
#include <arch/io.h>
#include <kernel/printk.h>
#include <lib/string.h>
#include <sync/spinlock.h>

uint64_t *kernel_pml4;
spinlock_t vmm_lock;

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
    extern char _kernel_start[];
    static const char probe[] = "x86_64-os";
    int code = vmm_kernel_writable((uint64_t)vmm_init);
    int data = vmm_kernel_writable((uint64_t)probe);
    if (code == 0 && data == 0)
        kprintf("[OK] Kernel code and read-only data are write-protected\n");
    else
        kprintf("[WARN] Kernel text or rodata is writable (%d, %d)\n", code, data);
    (void)_kernel_start;
}

uint64_t *vmm_kernel_pml4(void) {
    return kernel_pml4;
}

bool vmm_map(uint64_t virt, uint64_t phys, uint64_t flags) {
    return vmm_map_in(kernel_pml4, virt, phys, flags);
}
