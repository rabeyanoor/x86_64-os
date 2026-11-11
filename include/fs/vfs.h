#pragma once

#include <stdint.h>

#define DT_FILE 1
#define DT_DIR  2
#define DT_DEV  3

#define O_READ   0
#define O_CREATE 1
#define O_TRUNC  2
#define O_APPEND 4

#define PATH_MAX 128

struct node;
struct file;

struct file_ops {
    int64_t (*read)(struct file *f, void *buf, uint64_t n);
    int64_t (*write)(struct file *f, const void *buf, uint64_t n);
};

struct file {
    const struct file_ops *ops;
    struct node *node;
    uint64_t pos;
    int flags;
    int refs;
};

struct dirent {
    char name[64];
    uint64_t size;
    uint32_t type;
};

struct node {
    char name[64];
    int type;
    struct node *parent;
    struct node *children;
    struct node *sibling;
    uint8_t *data;
    uint64_t size, cap;
    int opens;
    uint8_t disk, dirty;
};

void vfs_init(const void *initrd, uint64_t size);
int vfs_resolve(const char *cwd, const char *path, char *out);
struct file *vfs_open(const char *path, int flags);
struct file *vfs_dup(struct file *f);
void vfs_close(struct file *f);
int vfs_readdir(const char *path, uint64_t index, struct dirent *out);
int vfs_stat(const char *path, struct dirent *out);
int vfs_mkdir(const char *path);
int vfs_unlink(const char *path);
int64_t vfs_read(struct file *f, void *buf, uint64_t n);
int64_t vfs_write(struct file *f, const void *buf, uint64_t n);
uint64_t vfs_used_bytes(void);
void vfs_mount_disk(void);
