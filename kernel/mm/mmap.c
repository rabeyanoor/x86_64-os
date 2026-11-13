#include <mm/mmap.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <process/process.h>
#include <arch/io.h>
#include <lib/string.h>

#define MAP_MAX (256UL * 1024 * 1024)

struct vma *mm_find(struct process *p, uint64_t addr) {
    for (int i = 0; i < p->nvmas; i++)
        if (addr >= p->vmas[i].start && addr < p->vmas[i].end)
            return &p->vmas[i];
    return 0;
}

uint64_t mm_page_flags(const struct vma *v) {
    uint64_t f = 0;
    if (v->prot != PROT_NONE)
        f |= PTE_USER;
    if (v->prot & PROT_WRITE)
        f |= PTE_WRITE;
    if (!(v->prot & PROT_EXEC))
        f |= PTE_NX;
    return f;
}

static void insert(struct process *p, struct vma v) {
    int i = p->nvmas;
    while (i > 0 && p->vmas[i - 1].start > v.start) {
        p->vmas[i] = p->vmas[i - 1];
        i--;
    }
    p->vmas[i] = v;
    p->nvmas++;
}

static int carve(struct process *p, uint64_t start, uint64_t end) {
    struct vma out[MAX_VMAS];
    int n = 0;
    for (int i = 0; i < p->nvmas; i++) {
        struct vma v = p->vmas[i];
        if (v.end <= start || v.start >= end) {
            if (n == MAX_VMAS)
                return -ENOMEM;
            out[n++] = v;
            continue;
        }
        if (v.start < start) {
            if (n == MAX_VMAS)
                return -ENOMEM;
            out[n] = v;
            out[n++].end = start;
        }
        if (v.end > end) {
            if (n == MAX_VMAS)
                return -ENOMEM;
            out[n] = v;
            out[n++].start = end;
        }
    }
    memcpy(p->vmas, out, n * sizeof out[0]);
    p->nvmas = n;
    return 0;
}

static void drop_pages(struct process *p, uint64_t start, uint64_t end) {
    for (uint64_t va = start; va < end; va += PAGE_SIZE) {
        uint64_t *pte = vmm_walk(p->pml4, va, false, 0);
        if (!pte || !(*pte & PTE_PRESENT))
            continue;
        uint64_t phys = *pte & PTE_ADDR;
        *pte = 0;
        invlpg(va);
        pmm_free(phys);
    }
}

static void set_pages(struct process *p, uint64_t start, uint64_t end, const struct vma *v) {
    uint64_t want = mm_page_flags(v);
    for (uint64_t va = start; va < end; va += PAGE_SIZE) {
        uint64_t *pte = vmm_walk(p->pml4, va, false, 0);
        if (!pte || !(*pte & PTE_PRESENT))
            continue;
        uint64_t e = *pte & ~(PTE_USER | PTE_WRITE | PTE_NX);
        uint64_t f = want;
        if (e & PTE_COW)
            f &= ~PTE_WRITE;
        *pte = e | f;
        invlpg(va);
    }
}

static int range_ok(uint64_t addr, uint64_t len) {
    return !(addr & (PAGE_SIZE - 1)) && len && len <= MAP_MAX && addr >= MMAP_BASE && addr + len <= MMAP_END;
}

static uint64_t find_gap(struct process *p, uint64_t len) {
    uint64_t at = MMAP_BASE;
    for (int i = 0; i < p->nvmas; i++) {
        if (p->vmas[i].start >= at + len)
            break;
        if (p->vmas[i].end > at)
            at = p->vmas[i].end;
    }
    return at + len <= MMAP_END ? at : 0;
}

int64_t mm_map(struct process *p, uint64_t addr, uint64_t len, int prot, int flags) {
    if (!(flags & MAP_ANONYMOUS))
        return -ENODEV;
    if (((flags & MAP_SHARED) != 0) == ((flags & MAP_PRIVATE) != 0))
        return -EINVAL;
    if (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC))
        return -EINVAL;
    len = (len + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (!len || len > MAP_MAX)
        return -EINVAL;
    if ((flags & MAP_SHARED) && len / PAGE_SIZE + 64 > pmm_free_pages())
        return -ENOMEM;
    uint64_t irq = irq_save();
    if (flags & MAP_FIXED) {
        if (!range_ok(addr, len)) {
            irq_restore(irq);
            return -EINVAL;
        }
        if (carve(p, addr, addr + len)) {
            irq_restore(irq);
            return -ENOMEM;
        }
        drop_pages(p, addr, addr + len);
    } else {
        addr = find_gap(p, len);
    }
    if (!addr || p->nvmas == MAX_VMAS) {
        irq_restore(irq);
        return -ENOMEM;
    }
    struct vma v = { addr, addr + len, (uint32_t)prot, (uint32_t)flags };
    insert(p, v);
    irq_restore(irq);
    if (flags & MAP_SHARED) {
        uint64_t f = mm_page_flags(&v);
        for (uint64_t va = addr; va < addr + len; va += PAGE_SIZE) {
            uint64_t phys = pmm_alloc();
            if (!phys || !vmm_map_in(p->pml4, va, phys, f)) {
                if (phys)
                    pmm_free(phys);
                mm_unmap(p, addr, len);
                return -ENOMEM;
            }
        }
    }
    return addr;
}

int mm_unmap(struct process *p, uint64_t addr, uint64_t len) {
    len = (len + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (!range_ok(addr, len))
        return -EINVAL;
    uint64_t irq = irq_save();
    int r = carve(p, addr, addr + len);
    if (!r)
        drop_pages(p, addr, addr + len);
    irq_restore(irq);
    return r;
}

int mm_protect(struct process *p, uint64_t addr, uint64_t len, int prot) {
    len = (len + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (!range_ok(addr, len) || (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC)))
        return -EINVAL;
    uint64_t irq = irq_save();
    for (uint64_t va = addr; va < addr + len;) {
        struct vma *v = mm_find(p, va);
        if (!v) {
            irq_restore(irq);
            return -ENOMEM;
        }
        va = v->end;
    }
    struct vma parts[MAX_VMAS];
    int n = 0;
    for (int i = 0; i < p->nvmas; i++) {
        struct vma v = p->vmas[i];
        if (v.end <= addr || v.start >= addr + len)
            continue;
        if (v.start < addr)
            v.start = addr;
        if (v.end > addr + len)
            v.end = addr + len;
        v.prot = prot;
        parts[n++] = v;
    }
    struct vma saved[MAX_VMAS];
    int saved_n = p->nvmas;
    memcpy(saved, p->vmas, sizeof saved);
    if (carve(p, addr, addr + len) || p->nvmas + n > MAX_VMAS) {
        memcpy(p->vmas, saved, sizeof saved);
        p->nvmas = saved_n;
        irq_restore(irq);
        return -ENOMEM;
    }
    for (int i = 0; i < n; i++) {
        insert(p, parts[i]);
        set_pages(p, parts[i].start, parts[i].end, &parts[i]);
    }
    irq_restore(irq);
    return 0;
}

void mm_fork(struct process *parent, struct process *child) {
    memcpy(child->vmas, parent->vmas, sizeof child->vmas);
    child->nvmas = parent->nvmas;
    for (int i = 0; i < parent->nvmas; i++) {
        struct vma *v = &parent->vmas[i];
        if (!(v->flags & MAP_SHARED))
            continue;
        for (uint64_t va = v->start; va < v->end; va += PAGE_SIZE) {
            uint64_t *a = vmm_walk(parent->pml4, va, false, 0);
            uint64_t *b = vmm_walk(child->pml4, va, false, 0);
            if (!a || !b || !(*a & PTE_PRESENT) || !(*b & PTE_PRESENT))
                continue;
            uint64_t f = mm_page_flags(v);
            *a = (*a & PTE_ADDR) | PTE_PRESENT | f;
            *b = (*b & PTE_ADDR) | PTE_PRESENT | f;
            invlpg(va);
        }
    }
}
