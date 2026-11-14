#include <fs/devfs.h>
#include <lib/string.h>
#include <drivers/rtc.h>

#define MAX_DEVICES 16

static struct {
    char name[16];
    uint32_t mode;
    uint32_t mtime;
    const struct file_ops *ops;
} devices[MAX_DEVICES];
static int count;

int devfs_add(const char *name, uint32_t mode, const struct file_ops *ops) {
    if (count == MAX_DEVICES || strlen(name) >= sizeof devices[0].name)
        return -ENOMEM;
    strcpy(devices[count].name, name);
    devices[count].mode = mode;
    devices[count].mtime = time_now();
    devices[count].ops = ops;
    count++;
    return 0;
}

static int find(const char *path) {
    if (path[0] != '/')
        return -1;
    for (int i = 0; i < count; i++)
        if (strcmp(devices[i].name, path + 1) == 0)
            return i;
    return -1;
}

static void fill(int i, struct dirent *out) {
    memset(out, 0, sizeof *out);
    strcpy(out->name, devices[i].name);
    out->type = DT_DEV;
    out->mode = devices[i].mode;
    out->uid = UID_ROOT;
    out->mtime = devices[i].mtime;
}

static int d_open(struct vfs_mount *m, const char *path, int flags, uint32_t uid, struct file *f) {
    (void)m;
    (void)flags;
    (void)uid;
    if (strcmp(path, "/") == 0)
        return -EISDIR;
    int i = find(path);
    if (i < 0)
        return -EPERM;
    f->ops = devices[i].ops;
    f->priv = 0;
    return 0;
}

static int d_stat(struct vfs_mount *m, const char *path, struct dirent *out) {
    (void)m;
    if (strcmp(path, "/") == 0) {
        memset(out, 0, sizeof *out);
        strcpy(out->name, "dev");
        out->type = DT_DIR;
        out->mode = 0755;
        out->uid = UID_ROOT;
        return 0;
    }
    int i = find(path);
    if (i < 0)
        return -ENOENT;
    fill(i, out);
    return 0;
}

static int d_readdir(struct vfs_mount *m, const char *path, uint64_t index, struct dirent *out) {
    (void)m;
    if (strcmp(path, "/") != 0)
        return find(path) < 0 ? -ENOENT : -ENOTDIR;
    if (index >= (uint64_t)count)
        return 0;
    fill((int)index, out);
    return 1;
}

static int d_refuse(struct vfs_mount *m, const char *path) {
    (void)m;
    (void)path;
    return -EPERM;
}

static int d_mkdir(struct vfs_mount *m, const char *path, uint32_t uid) {
    (void)uid;
    return d_refuse(m, path);
}

const struct fs_ops devfs_ops = {
    .open = d_open, .stat = d_stat, .readdir = d_readdir,
    .mkdir = d_mkdir, .unlink = d_refuse,
};
