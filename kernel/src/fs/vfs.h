#pragma once

#include <stdint.h>

struct file;

struct file_ops {
    int64_t (*read)(struct file *f, void *buf, uint64_t n);
    int64_t (*write)(struct file *f, const void *buf, uint64_t n);
};

struct file {
    const struct file_ops *ops;
    const uint8_t *data;
    uint64_t size;
    uint64_t pos;
    int refs;
};

#define DT_FILE 1
#define DT_DIR  2

struct dirent {
    char name[64];
    uint64_t size;
    uint32_t type;
};

void vfs_init(const void *initrd, uint64_t size);
struct file *vfs_open(const char *path);
struct file *vfs_dup(struct file *f);
void vfs_close(struct file *f);
int vfs_readdir(const char *path, uint64_t index, struct dirent *out);
int64_t vfs_read(struct file *f, void *buf, uint64_t n);
int64_t vfs_write(struct file *f, const void *buf, uint64_t n);
