#pragma once

#include <stdint.h>
#include <fs/vfs.h>

struct tar_entry {
    char path[100];
    const uint8_t *data;
    uint64_t size;
    uint32_t type;
    uint32_t mode;
};

int initramfs_load(const void *archive, uint64_t size);
const struct tar_entry *initramfs_entry(int i);
