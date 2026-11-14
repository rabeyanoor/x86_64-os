#include <mm/memtest.h>
#include <mm/pmm.h>
#include <kernel/printk.h>

static const uint64_t patterns[] = { 0x5555555555555555ULL, 0xAAAAAAAAAAAAAAAAULL, 0, ~0ULL };

static uint64_t test_page(uint64_t phys) {
    volatile uint64_t *p = PHYS_TO_VIRT(phys);
    uint64_t words = PAGE_SIZE / 8, errors = 0;
    for (unsigned k = 0; k < sizeof patterns / sizeof *patterns; k++) {
        for (uint64_t i = 0; i < words; i++)
            p[i] = patterns[k];
        for (uint64_t i = 0; i < words; i++)
            errors += p[i] != patterns[k];
    }
    for (uint64_t i = 0; i < words; i++)
        p[i] = phys + i * 8;
    for (uint64_t i = 0; i < words; i++)
        errors += p[i] != phys + i * 8;
    return errors;
}

void memtest_run(struct memtest_result *out) {
    out->pages = out->errors = 0;
    uint64_t chain = 0;
    uint64_t total = pmm_free_pages(), step = total / 10 ? total / 10 : 1;
    kprintf("Memory test: checking %lu MB of free memory\n", total * PAGE_SIZE / (1024 * 1024));
    for (;;) {
        uint64_t phys = pmm_alloc();
        if (!phys)
            break;
        out->errors += test_page(phys);
        *(uint64_t *)PHYS_TO_VIRT(phys) = chain;
        chain = phys;
        if (++out->pages % step == 0)
            kprintf("  %lu%%\n", out->pages * 100 / total);
    }
    while (chain) {
        uint64_t next = *(uint64_t *)PHYS_TO_VIRT(chain);
        pmm_free(chain);
        chain = next;
    }
    kprintf("[%s] Memory test: %lu MB tested, %lu errors\n", out->errors ? "!!" : "OK",
            out->pages * PAGE_SIZE / (1024 * 1024), out->errors);
}
