#pragma once

#include <stdint.h>
#include <uapi/abi.h>

#define PATH_MAX 128
#define MAX_MOUNTS 12

struct file;
struct vfs_mount;

struct file_ops {
    int64_t (*read)(struct file *f, void *buf, uint64_t n);
    int64_t (*write)(struct file *f, const void *buf, uint64_t n);
    void (*close)(struct file *f);
    int64_t (*size)(struct file *f);
    int (*poll)(struct file *f);
};

struct file {
    const struct file_ops *ops;
    void *priv;
    uint64_t pos;
    int flags;
    int readable, writable;
    int refs;
    struct vfs_mount *mnt;
};

struct fs_ops {
    int (*open)(struct vfs_mount *m, const char *path, int flags, uint32_t uid, struct file *f);
    int (*stat)(struct vfs_mount *m, const char *path, struct dirent *out);
    int (*readdir)(struct vfs_mount *m, const char *path, uint64_t index, struct dirent *out);
    int (*mkdir)(struct vfs_mount *m, const char *path, uint32_t uid);
    int (*unlink)(struct vfs_mount *m, const char *path);
    int (*chmod)(struct vfs_mount *m, const char *path, uint32_t mode);
    int (*chown)(struct vfs_mount *m, const char *path, uint32_t owner);
    void (*unmount)(struct vfs_mount *m);
    uint64_t (*used_bytes)(struct vfs_mount *m);
};

struct vfs_mount {
    int used;
    char target[PATH_MAX];
    char source[32];
    char type[16];
    const struct fs_ops *ops;
    void *fs;
    int open_files;
};

void vfs_init(const void *initrd, uint64_t size);
int vfs_resolve(const char *cwd, const char *path, char *out);

int vfs_open_as(const char *path, int flags, uint32_t uid, struct file **out);
struct file *vfs_open(const char *path, int flags);
struct file *vfs_dup(struct file *f);
void vfs_close(struct file *f);
int64_t vfs_read(struct file *f, void *buf, uint64_t n);
int64_t vfs_write(struct file *f, const void *buf, uint64_t n);

int vfs_stat(const char *path, struct dirent *out);
int vfs_readdir(const char *path, uint64_t index, struct dirent *out);
int vfs_mkdir(const char *path, uint32_t uid);
int vfs_unlink(const char *path, uint32_t uid);
int vfs_chmod(const char *path, uint32_t mode, uint32_t uid);
int vfs_chown(const char *path, uint32_t owner, uint32_t uid);
int vfs_access(const char *path, uint32_t uid, int want);

int vfs_mount(const char *source, const char *target, const char *type);
int vfs_umount(const char *target);
int vfs_mount_info(int index, struct mount_info *out);
uint64_t vfs_used_bytes(void);
void vfs_mount_disk(void);
void vfs_load_installed(void);

struct file *file_alloc(void);
void file_free(struct file *f);
const struct file_ops *dev_console_ops(void);
const struct file_ops *dev_null_ops(void);
const struct file_ops *dev_zero_ops(void);
const struct file_ops *dev_disk_ops(void);
const struct file_ops *dev_random_ops(void);
int64_t vfs_seek(struct file *f, int64_t offset, int whence);
int vfs_poll(struct file *f);
int pipe_create(struct file **read_end, struct file **write_end);
