#pragma once

#include <stdint.h>
#include <kernel/limine.h>

struct boot_info {
    struct limine_framebuffer *framebuffer;
    struct limine_memmap_response *memmap;
    uint64_t hhdm_offset;
    const void *initrd;
    uint64_t initrd_size;
    int uefi;
    const char *loader_name;
    const char *loader_version;
};

int boot_info_collect(void);
const struct boot_info *boot_info(void);
