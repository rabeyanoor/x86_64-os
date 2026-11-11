#include <mm/pmm.h>
#include <lib/string.h>
#include <lib/kprintf.h>
#include <drivers/serial.h>
#include <proc/spinlock.h>

uint64_t hhdm_offset;

static uint8_t *bitmap;
static uint64_t bitmap_pages;
static uint64_t free_count, total_count;
static uint64_t next_hint;
static spinlock_t lock;

static inline void bit_set(uint64_t i) { bitmap[i / 8] |= 1 << (i % 8); }
static inline void bit_clear(uint64_t i) { bitmap[i / 8] &= ~(1 << (i % 8)); }
static inline int bit_test(uint64_t i) { return bitmap[i / 8] & (1 << (i % 8)); }

static const char *type_name(uint64_t t) {
    static const char *names[] = {
        "usable", "reserved", "ACPI reclaimable", "ACPI NVS", "bad memory",
        "bootloader reclaimable", "kernel and modules", "framebuffer", "reserved (mapped)",
    };
    return t < sizeof names / sizeof *names ? names[t] : "unknown";
}

void pmm_init(struct limine_memmap_response *memmap, uint64_t hhdm) {
    hhdm_offset = hhdm;

    uint64_t top = 0;
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry *e = memmap->entries[i];
        char line[96];
        ksnprintf(line, sizeof line, "  mem %016lx-%016lx %s\n", e->base, e->base + e->length, type_name(e->type));
        serial_write(line);
        if (e->type == LIMINE_MEMMAP_USABLE && e->base + e->length > top)
            top = e->base + e->length;
    }
    bitmap_pages = top / PAGE_SIZE;
    uint64_t bitmap_bytes = (bitmap_pages + 7) / 8;

    uint64_t bitmap_phys = 0;
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry *e = memmap->entries[i];
        uint64_t base = e->base ? e->base : PAGE_SIZE;
        uint64_t end = e->base + e->length;
        if (e->type == LIMINE_MEMMAP_USABLE && end > base && end - base >= bitmap_bytes) {
            bitmap_phys = base;
            break;
        }
    }
    if (!bitmap_phys)
        panic("pmm: no room for a %lu byte bitmap", bitmap_bytes);
    bitmap = PHYS_TO_VIRT(bitmap_phys);
    memset(bitmap, 0xFF, bitmap_bytes);

    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry *e = memmap->entries[i];
        if (e->type != LIMINE_MEMMAP_USABLE)
            continue;
        for (uint64_t p = e->base / PAGE_SIZE; p < (e->base + e->length) / PAGE_SIZE; p++) {
            bit_clear(p);
            free_count++;
        }
    }

    for (uint64_t p = bitmap_phys / PAGE_SIZE; p < (bitmap_phys + bitmap_bytes + PAGE_SIZE - 1) / PAGE_SIZE; p++) {
        bit_set(p);
        free_count--;
    }
    if (!bit_test(0)) {
        bit_set(0);
        free_count--;
    }
    total_count = free_count;
    kprintf("[OK] Memory detected: %lu MB free\n", free_count * PAGE_SIZE / (1024 * 1024));
}

uint64_t pmm_alloc(void) {
    uint64_t flags = spin_lock_irqsave(&lock);
    for (uint64_t n = 0; n < bitmap_pages; n++) {
        uint64_t i = (next_hint + n) % bitmap_pages;
        if (bitmap[i / 8] == 0xFF) {
            n += 7 - (i % 8);
            continue;
        }
        if (!bit_test(i)) {
            bit_set(i);
            free_count--;
            next_hint = i + 1;
            spin_unlock_irqrestore(&lock, flags);
            uint64_t phys = i * PAGE_SIZE;
            memset(PHYS_TO_VIRT(phys), 0, PAGE_SIZE);
            return phys;
        }
    }
    spin_unlock_irqrestore(&lock, flags);
    return 0;
}

uint64_t pmm_alloc_contig(uint64_t count) {
    uint64_t flags = spin_lock_irqsave(&lock);
    uint64_t run = 0;
    for (uint64_t i = 1; i < bitmap_pages; i++) {
        run = bit_test(i) ? 0 : run + 1;
        if (run == count) {
            uint64_t first = i + 1 - count;
            for (uint64_t j = first; j <= i; j++)
                bit_set(j);
            free_count -= count;
            spin_unlock_irqrestore(&lock, flags);
            memset(PHYS_TO_VIRT(first * PAGE_SIZE), 0, count * PAGE_SIZE);
            return first * PAGE_SIZE;
        }
    }
    spin_unlock_irqrestore(&lock, flags);
    return 0;
}

void pmm_free(uint64_t phys) {
    uint64_t i = phys / PAGE_SIZE;
    if (phys % PAGE_SIZE || i >= bitmap_pages)
        panic("pmm_free: bad address %lx", phys);
    uint64_t flags = spin_lock_irqsave(&lock);
    if (!bit_test(i))
        panic("pmm_free: double free of %lx", phys);
    bit_clear(i);
    free_count++;
    if (i < next_hint)
        next_hint = i;
    spin_unlock_irqrestore(&lock, flags);
}

uint64_t pmm_free_pages(void) { return free_count; }
uint64_t pmm_total_pages(void) { return total_count; }
