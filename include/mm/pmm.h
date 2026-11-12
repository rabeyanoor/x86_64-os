#pragma once

#include <stdint.h>
#include <stddef.h>
#include <kernel/limine.h>

#define PAGE_SIZE 4096UL

extern uint64_t hhdm_offset;

#define PHYS_TO_VIRT(p) ((void *)((uint64_t)(p) + hhdm_offset))
#define VIRT_TO_PHYS(v) ((uint64_t)(v) - hhdm_offset)

void pmm_init(struct limine_memmap_response *memmap, uint64_t hhdm);
uint64_t pmm_alloc(void);
uint64_t pmm_alloc_contig(uint64_t count);
void pmm_free(uint64_t phys);
void pmm_ref(uint64_t phys);
int pmm_refcount(uint64_t phys);
void *alloc_page(void);
void free_page(void *page);
uint64_t pmm_free_pages(void);
uint64_t pmm_total_pages(void);
