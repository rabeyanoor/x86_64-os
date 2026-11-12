#include <process/elf.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <lib/string.h>

struct elf_header {
    uint8_t ident[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
} __attribute__((packed));

struct elf_phdr {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
} __attribute__((packed));

#define PT_LOAD 1
#define PF_X 1
#define PF_W 2

int elf_load(uint64_t *pml4, const uint8_t *image, uint64_t size, uint64_t *entry, uint64_t *top) {
    const struct elf_header *h = (const struct elf_header *)image;
    if (size < sizeof *h || memcmp(h->ident, "\x7f" "ELF", 4) != 0)
        return -1;
    if (h->ident[4] != 2 || h->machine != 0x3E || h->type != 2)
        return -1;
    if (h->phentsize != sizeof(struct elf_phdr) || h->phoff > size ||
        (uint64_t)h->phnum * sizeof(struct elf_phdr) > size - h->phoff)
        return -1;
    if (h->entry < PAGE_SIZE || h->entry >= USER_TOP)
        return -1;

    uint64_t highest = 0;
    for (int i = 0; i < h->phnum; i++) {
        const struct elf_phdr *ph = (const struct elf_phdr *)(image + h->phoff) + i;
        if (ph->type != PT_LOAD || ph->memsz == 0)
            continue;
        if (ph->filesz > size || ph->offset > size - ph->filesz || ph->filesz > ph->memsz)
            return -1;
        if (ph->vaddr < PAGE_SIZE || ph->memsz > USER_TOP || ph->vaddr > USER_TOP - ph->memsz)
            return -1;

        uint64_t flags = PTE_USER;
        if (ph->flags & PF_W)
            flags |= PTE_WRITE;
        if (!(ph->flags & PF_X))
            flags |= PTE_NX;

        uint64_t start = ph->vaddr & ~0xFFFUL;
        uint64_t end = (ph->vaddr + ph->memsz + 0xFFF) & ~0xFFFUL;
        for (uint64_t va = start; va < end; va += PAGE_SIZE) {
            uint64_t phys = vmm_translate(pml4, va) & PTE_ADDR;
            if (!phys) {
                phys = pmm_alloc();
                if (!phys)
                    return -1;
            }
            if (!vmm_map_in(pml4, va, phys, flags))
                return -1;
            uint8_t *page = PHYS_TO_VIRT(phys);
            uint64_t file_lo = ph->vaddr, file_hi = ph->vaddr + ph->filesz;
            uint64_t lo = va > file_lo ? va : file_lo;
            uint64_t hi = va + PAGE_SIZE < file_hi ? va + PAGE_SIZE : file_hi;
            if (lo < hi)
                memcpy(page + (lo - va), image + ph->offset + (lo - ph->vaddr), hi - lo);
        }
        if (end > highest)
            highest = end;
    }
    *entry = h->entry;
    *top = highest;
    return 0;
}
