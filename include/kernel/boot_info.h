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
    const char *cmdline;
    uint64_t rsdp;
    struct limine_mp_response *mp;
};

int boot_info_collect(void);
const struct boot_info *boot_info(void);
int boot_option(const char *key, char *value, int size);
int boot_flag_off(const char *key);
const void *boot_module(const char *name, uint64_t *size);
