#pragma once

#include <stdint.h>
#include <stdbool.h>

#define PTE_PRESENT  (1UL << 0)
#define PTE_WRITE    (1UL << 1)
#define PTE_USER     (1UL << 2)
#define PTE_HUGE     (1UL << 7)
#define PTE_NX       (1UL << 63)
#define PTE_ADDR     0x000FFFFFFFFFF000UL

void vmm_init(void);
bool vmm_map(uint64_t virt, uint64_t phys, uint64_t flags);
uint64_t vmm_unmap(uint64_t virt);
uint64_t vmm_virt_to_phys(uint64_t virt);
uint64_t *vmm_kernel_pml4(void);
