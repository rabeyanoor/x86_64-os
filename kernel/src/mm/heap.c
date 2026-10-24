#include <stdint.h>
#include <mm/heap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <lib/string.h>
#include <lib/kprintf.h>
#include <proc/spinlock.h>

#define HEAP_BASE  0xFFFFA00000000000UL
#define HEAP_MAX   (512UL * 1024 * 1024)
#define ALIGN      16
#define MAGIC      0x6B6D616C6C6F6321UL

struct block {
    uint64_t magic;
    size_t size;
    int free;
    struct block *next, *prev;
} __attribute__((aligned(ALIGN)));

static struct block *head, *tail;
static uint64_t heap_end;
static size_t used_bytes;
static spinlock_t lock;

static bool grow(size_t bytes) {
    size_t pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    if (heap_end - HEAP_BASE + pages * PAGE_SIZE > HEAP_MAX)
        return false;
    uint64_t start = heap_end;
    for (size_t i = 0; i < pages; i++) {
        uint64_t phys = pmm_alloc();
        if (!phys || !vmm_map(heap_end, phys, PTE_WRITE | PTE_NX))
            return false;
        heap_end += PAGE_SIZE;
    }

    size_t added = pages * PAGE_SIZE;
    if (tail && tail->free) {
        tail->size += added;
    } else {
        struct block *b = (struct block *)start;
        b->magic = MAGIC;
        b->size = added - sizeof(struct block);
        b->free = 1;
        b->next = 0;
        b->prev = tail;
        if (tail)
            tail->next = b;
        else
            head = b;
        tail = b;
    }
    return true;
}

void heap_init(void) {
    heap_end = HEAP_BASE;
    if (!grow(64 * 1024))
        panic("heap: cannot map the first pages");
    kprintf("heap: ready at %lx\n", HEAP_BASE);
}

static void split(struct block *b, size_t size) {
    if (b->size < size + sizeof(struct block) + ALIGN)
        return;
    struct block *n = (struct block *)((uint8_t *)(b + 1) + size);
    n->magic = MAGIC;
    n->size = b->size - size - sizeof(struct block);
    n->free = 1;
    n->next = b->next;
    n->prev = b;
    if (b->next)
        b->next->prev = n;
    else
        tail = n;
    b->next = n;
    b->size = size;
}

void *kmalloc(size_t size) {
    if (size == 0)
        return 0;
    size = (size + ALIGN - 1) & ~(size_t)(ALIGN - 1);
    uint64_t flags = spin_lock_irqsave(&lock);
    for (;;) {
        for (struct block *b = head; b; b = b->next) {
            if (b->free && b->size >= size) {
                split(b, size);
                b->free = 0;
                used_bytes += b->size;
                spin_unlock_irqrestore(&lock, flags);
                return b + 1;
            }
        }
        if (!grow(size + sizeof(struct block))) {
            spin_unlock_irqrestore(&lock, flags);
            return 0;
        }
    }
}

void *kzalloc(size_t size) {
    void *p = kmalloc(size);
    if (p)
        memset(p, 0, size);
    return p;
}

static void merge_next(struct block *b) {
    struct block *n = b->next;
    b->size += sizeof(struct block) + n->size;
    b->next = n->next;
    if (n->next)
        n->next->prev = b;
    else
        tail = b;
    n->magic = 0;
}

void kfree(void *ptr) {
    if (!ptr)
        return;
    struct block *b = (struct block *)ptr - 1;
    uint64_t flags = spin_lock_irqsave(&lock);
    if (b->magic != MAGIC)
        panic("kfree: %p was not allocated by kmalloc", ptr);
    if (b->free)
        panic("kfree: double free of %p", ptr);
    b->free = 1;
    used_bytes -= b->size;
    if (b->next && b->next->free)
        merge_next(b);
    if (b->prev && b->prev->free)
        merge_next(b->prev);
    spin_unlock_irqrestore(&lock, flags);
}

size_t heap_used(void) { return used_bytes; }
size_t heap_size(void) { return heap_end - HEAP_BASE; }

void heap_selftest(void) {
    enum { N = 64, ROUNDS = 1000 };
    void *ptrs[N] = {0};
    size_t start_used = heap_used();
    uint32_t seed = 12345;

    for (int round = 0; round < ROUNDS; round++) {
        seed = seed * 1103515245 + 12345;
        int i = (seed >> 16) % N;
        if (ptrs[i]) {
            uint8_t *p = ptrs[i];
            if (p[0] != (uint8_t)i)
                panic("heap test: block %d was overwritten", i);
            kfree(p);
            ptrs[i] = 0;
        } else {
            size_t size = 1 + (seed >> 8) % 8192;
            uint8_t *p = kmalloc(size);
            if (!p)
                panic("heap test: out of memory at round %d", round);
            memset(p, (uint8_t)i, size);
            ptrs[i] = p;
        }
    }
    for (int i = 0; i < N; i++)
        kfree(ptrs[i]);

    if (heap_used() != start_used)
        panic("heap test: %lu bytes leaked", heap_used() - start_used);
    kprintf("heap: %d kmalloc/kfree rounds passed, no leaks (heap %lu KB)\n",
            ROUNDS, heap_size() / 1024);
}
