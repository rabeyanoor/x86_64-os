#pragma once

#include <stdint.h>

struct fat_entry {
    char name[64];
    int dir;
    uint32_t size;
    uint16_t date, time;
};

typedef void (*fat_visit)(const struct fat_entry *e, void *ctx);

#include <fs/vfs.h>

extern const struct fs_ops fat32_ops;

int fat_mount(void);
void fat_unmount(void);
int fat_stat(const char *path, struct fat_entry *out);
int fat_mounted(void);
int fat_valid_name(const char *name);
int fat_list(const char *path, fat_visit fn, void *ctx);
int64_t fat_read(const char *path, void *buf, uint64_t max);
int fat_write(const char *path, const void *data, uint64_t size);
int fat_mkdir(const char *path);
int fat_remove(const char *path);
uint64_t fat_total_kb(void);
uint64_t fat_free_kb(void);
int fat_format(uint64_t start, uint64_t sectors, const char *label);
