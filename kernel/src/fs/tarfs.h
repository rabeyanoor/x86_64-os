#pragma once

#include <stdint.h>
#include <fs/vfs.h>

struct tar_entry {
    char path[100];
    const uint8_t *data;
    uint64_t size;
    uint32_t type;
};

int tarfs_load(const void *archive, uint64_t size);
const struct tar_entry *tarfs_find(const char *path);
int tarfs_list(const char *dir, uint64_t index, struct dirent *out);
