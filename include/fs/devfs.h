#pragma once

#include <fs/vfs.h>

extern const struct fs_ops devfs_ops;

int devfs_add(const char *name, uint32_t mode, const struct file_ops *ops);
