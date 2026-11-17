#pragma once

#include <fs/vfs.h>

extern const struct fs_ops ext2_ops;

int ext2_mount(void);
int ext2_mounted(void);
