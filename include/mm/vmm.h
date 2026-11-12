#pragma once

#include <stdint.h>
#include <stdbool.h>

#define PTE_PRESENT  (1UL << 0)
#define PTE_WRITE    (1UL << 1)
#define PTE_USER     (1UL << 2)
#define PTE_HUGE     (1UL << 7)
#define PTE_COW      (1UL << 9)
#define PTE_NX       (1UL << 63)
#define PTE_ADDR     0x000FFFFFFFFFF000UL

#define USER_TOP     0x0000800000000000UL

void vmm_init(void);
bool vmm_map(uint64_t virt, uint64_t phys, uint64_t flags);
uint64_t vmm_unmap(uint64_t virt);
uint64_t vmm_virt_to_phys(uint64_t virt);
uint64_t *vmm_kernel_pml4(void);

uint64_t *vmm_new_space(void);
void vmm_free_space(uint64_t *pml4);
uint64_t *vmm_clone_space(uint64_t *src);
uint64_t *vmm_walk(uint64_t *pml4, uint64_t virt, bool create, uint64_t flags);
uint64_t vmm_user_pages(uint64_t *pml4);
int vmm_user_access(uint64_t *pml4, uint64_t virt, int write);
int map_page(uintptr_t virtual_addr, uintptr_t physical_addr);
int vmm_kernel_writable(uint64_t virt);
bool vmm_map_in(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags);
uint64_t vmm_translate(uint64_t *pml4, uint64_t virt);
void vmm_switch(uint64_t *pml4);
