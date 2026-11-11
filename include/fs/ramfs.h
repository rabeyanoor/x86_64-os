#pragma once

#include <fs/vfs.h>

extern const struct fs_ops ramfs_ops;

void *ramfs_create(void);
int ramfs_mknod(void *fs, const char *path, int type, uint32_t mode, uint32_t uid,
                const struct file_ops *dev, void *dev_priv);
int ramfs_put(void *fs, const char *path, const void *data, uint64_t size, uint32_t mode, uint32_t uid);
int ramfs_chown(void *fs, const char *path, uint32_t uid);
