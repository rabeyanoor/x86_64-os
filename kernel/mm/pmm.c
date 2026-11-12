#include <mm/pmm.h>
#include <lib/string.h>
#include <lib/bitmap.h>
#include <kernel/printk.h>
#include <drivers/serial.h>
#include <sync/spinlock.h>

uint64_t hhdm_offset;

static uint8_t *bitmap;
static uint16_t *refs;
static uint64_t bitmap_pages;
static uint64_t free_count, total_count;
static uint64_t next_hint;
static spinlock_t lock;

static inline void bit_set(uint64_t i) { bitmap_set(bitmap, i); }
static inline void bit_clear(uint64_t i) { bitmap_clear(bitmap, i); }
static inline int bit_test(uint64_t i) { return bitmap_test(bitmap, i); }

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
    uint64_t refs_offset = (bitmap_bytes + 15) & ~15ULL;
    uint64_t meta_bytes = refs_offset + bitmap_pages * sizeof(uint16_t);

    uint64_t bitmap_phys = 0;
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry *e = memmap->entries[i];
        uint64_t base = e->base ? e->base : PAGE_SIZE;
        uint64_t end = e->base + e->length;
        if (e->type == LIMINE_MEMMAP_USABLE && end > base && end - base >= meta_bytes) {
            bitmap_phys = base;
            break;
        }
    }
    if (!bitmap_phys)
        panic("pmm: no room for a %lu byte bitmap", bitmap_bytes);
    bitmap = PHYS_TO_VIRT(bitmap_phys);
    memset(bitmap, 0xFF, bitmap_bytes);
    refs = (uint16_t *)((uint8_t *)bitmap + refs_offset);
    memset(refs, 0, bitmap_pages * sizeof(uint16_t));

    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry *e = memmap->entries[i];
        if (e->type != LIMINE_MEMMAP_USABLE)
            continue;
        for (uint64_t p = e->base / PAGE_SIZE; p < (e->base + e->length) / PAGE_SIZE; p++) {
            bit_clear(p);
            free_count++;
        }
    }

    for (uint64_t p = bitmap_phys / PAGE_SIZE; p < (bitmap_phys + meta_bytes + PAGE_SIZE - 1) / PAGE_SIZE; p++) {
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
    uint64_t i = bitmap_find_clear(bitmap, bitmap_pages, next_hint);
    if (i >= bitmap_pages) {
        spin_unlock_irqrestore(&lock, flags);
        return 0;
    }
    bit_set(i);
    refs[i] = 1;
    free_count--;
    next_hint = i + 1;
    spin_unlock_irqrestore(&lock, flags);
    uint64_t phys = i * PAGE_SIZE;
    memset(PHYS_TO_VIRT(phys), 0, PAGE_SIZE);
    return phys;
}

uint64_t pmm_alloc_contig(uint64_t count) {
    uint64_t flags = spin_lock_irqsave(&lock);
    uint64_t first = bitmap_find_run(bitmap, bitmap_pages, count);
    if (first >= bitmap_pages) {
        spin_unlock_irqrestore(&lock, flags);
        return 0;
    }
    for (uint64_t j = first; j < first + count; j++) {
        bit_set(j);
        refs[j] = 1;
    }
    free_count -= count;
    spin_unlock_irqrestore(&lock, flags);
    memset(PHYS_TO_VIRT(first * PAGE_SIZE), 0, count * PAGE_SIZE);
    return first * PAGE_SIZE;
}

void pmm_free(uint64_t phys) {
    uint64_t i = phys / PAGE_SIZE;
    if (phys % PAGE_SIZE || i >= bitmap_pages)
        panic("pmm_free: bad address %lx", phys);
    uint64_t flags = spin_lock_irqsave(&lock);
    if (!bit_test(i))
        panic("pmm_free: double free of %lx", phys);
    if (refs[i] > 1) {
        refs[i]--;
        spin_unlock_irqrestore(&lock, flags);
        return;
    }
    refs[i] = 0;
    bit_clear(i);
    free_count++;
    if (i < next_hint)
        next_hint = i;
    spin_unlock_irqrestore(&lock, flags);
}

uint64_t pmm_free_pages(void) { return free_count; }
uint64_t pmm_total_pages(void) { return total_count; }

void *alloc_page(void) {
    uint64_t phys = pmm_alloc();
    return phys ? PHYS_TO_VIRT(phys) : 0;
}

void free_page(void *page) {
    pmm_free(VIRT_TO_PHYS(page));
}

void pmm_ref(uint64_t phys) {
    uint64_t i = phys / PAGE_SIZE;
    uint64_t flags = spin_lock_irqsave(&lock);
    if (i < bitmap_pages && bit_test(i) && refs[i] < 0xFFFF)
        refs[i]++;
    spin_unlock_irqrestore(&lock, flags);
}

int pmm_refcount(uint64_t phys) {
    uint64_t i = phys / PAGE_SIZE;
    return i < bitmap_pages ? refs[i] : 0;
}
