#include <fs/vfs.h>
#include <fs/ext2.h>
#include <fs/ramfs.h>
#include <fs/fat32.h>
#include <fs/initramfs.h>
#include <fs/devfs.h>
#include <fs/procfs.h>
#include <drivers/virtio_blk.h>
#include <sync/sync.h>
#include <lib/string.h>
#include <kernel/printk.h>
#include <mm/heap.h>

static struct vfs_mount mounts[MAX_MOUNTS];
static mutex_t mount_lock;

int vfs_resolve(const char *cwd, const char *path, char *out) {
    char tmp[PATH_MAX * 2];
    if (path[0] == '/') {
        strncpy(tmp, path, sizeof tmp - 1);
    } else {
        strncpy(tmp, cwd && cwd[0] ? cwd : "/", sizeof tmp - 1);
        uint64_t n = strlen(tmp);
        if (n + 1 + strlen(path) >= sizeof tmp)
            return -EINVAL;
        tmp[n] = '/';
        strcpy(tmp + n + 1, path);
    }
    tmp[sizeof tmp - 1] = 0;

    uint64_t len = 0;
    out[0] = 0;
    char *p = tmp;
    while (*p) {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        char *start = p;
        while (*p && *p != '/')
            p++;
        uint64_t seg = p - start;
        if (seg == 1 && start[0] == '.')
            continue;
        if (seg == 2 && start[0] == '.' && start[1] == '.') {
            while (len > 0 && out[len - 1] != '/')
                len--;
            if (len > 0)
                len--;
            out[len] = 0;
            continue;
        }
        if (seg >= 64 || len + 1 + seg >= PATH_MAX)
            return -EINVAL;
        out[len++] = '/';
        memcpy(out + len, start, seg);
        len += seg;
        out[len] = 0;
    }
    if (len == 0)
        strcpy(out, "/");
    return 0;
}

static struct vfs_mount *find_mount(const char *path, const char **rel) {
    struct vfs_mount *best = 0;
    uint64_t best_len = 0;
    for (int i = 0; i < MAX_MOUNTS; i++) {
        struct vfs_mount *m = &mounts[i];
        if (!m->used)
            continue;
        uint64_t n = strlen(m->target);
        int match = strcmp(m->target, "/") == 0
                 || (strncmp(path, m->target, n) == 0 && (path[n] == 0 || path[n] == '/'));
        if (match && (!best || n > best_len)) {
            best = m;
            best_len = n;
        }
    }
    if (best && rel) {
        const char *r = strcmp(best->target, "/") == 0 ? path : path + best_len;
        *rel = *r ? r : "/";
    }
    return best;
}

static int parent_path(const char *path, char *out) {
    strncpy(out, path, PATH_MAX - 1);
    out[PATH_MAX - 1] = 0;
    char *slash = 0;
    for (char *p = out; *p; p++)
        if (*p == '/')
            slash = p;
    if (!slash || strcmp(path, "/") == 0)
        return -ENOENT;
    if (slash == out)
        out[1] = 0;
    else
        *slash = 0;
    return 0;
}

static int allowed(const struct dirent *st, uint32_t uid, int want) {
    if (uid == UID_ROOT)
        return 1;
    uint32_t bits = st->uid == uid ? (st->mode >> 6) & 7 : st->mode & 7;
    return (bits & want) == (uint32_t)want;
}

int vfs_stat(const char *path, struct dirent *out) {
    const char *rel;
    struct vfs_mount *m = find_mount(path, &rel);
    if (!m)
        return -ENOENT;
    int r = m->ops->stat(m, rel, out);
    if (r == 0 && strcmp(rel, "/") == 0 && strcmp(m->target, "/") != 0) {
        const char *name = m->target;
        for (const char *p = m->target; *p; p++)
            if (*p == '/')
                name = p + 1;
        strncpy(out->name, name, sizeof out->name - 1);
    }
    return r;
}

int vfs_access(const char *path, uint32_t uid, int want) {
    struct dirent st;
    int r = vfs_stat(path, &st);
    if (r)
        return r;
    return allowed(&st, uid, want) ? 0 : -EACCES;
}

static int check_parent(const char *path, uint32_t uid) {
    char parent[PATH_MAX];
    struct dirent st;
    if (parent_path(path, parent) || vfs_stat(parent, &st))
        return -ENOENT;
    if (st.type != DT_DIR)
        return -ENOTDIR;
    return allowed(&st, uid, 2) ? 0 : -EACCES;
}

int vfs_open_as(const char *path, int flags, uint32_t uid, struct file **out) {
    int write = (flags & (O_WRITE | O_CREATE | O_TRUNC | O_APPEND)) != 0;
    struct dirent st;
    int exists = vfs_stat(path, &st) == 0;
    if (exists) {
        if (st.type == DT_DIR)
            return -EISDIR;
        if (write && !allowed(&st, uid, 2))
            return -EACCES;
        if (!write && !allowed(&st, uid, 4))
            return -EACCES;
    } else {
        if (!(flags & O_CREATE))
            return -ENOENT;
        int r = check_parent(path, uid);
        if (r)
            return r;
    }
    const char *rel;
    struct vfs_mount *m = find_mount(path, &rel);
    struct file *f = file_alloc();
    if (!m || !f) {
        file_free(f);
        return -ENOMEM;
    }
    f->flags = flags;
    int r = m->ops->open(m, rel, flags, uid, f);
    if (r) {
        file_free(f);
        return r;
    }
    f->readable = !exists || allowed(&st, uid, 4);
    f->writable = write;
    f->mnt = m;
    __atomic_add_fetch(&m->open_files, 1, __ATOMIC_SEQ_CST);
    *out = f;
    return 0;
}

struct file *vfs_open(const char *path, int flags) {
    struct file *f = 0;
    if (vfs_open_as(path, flags, UID_ROOT, &f))
        return 0;
    f->readable = 1;
    f->writable = 1;
    return f;
}

int vfs_readdir(const char *path, uint64_t index, struct dirent *out) {
    const char *rel;
    struct vfs_mount *m = find_mount(path, &rel);
    return m ? m->ops->readdir(m, rel, index, out) : -ENOENT;
}

int vfs_mkdir(const char *path, uint32_t uid) {
    struct dirent st;
    if (vfs_stat(path, &st) == 0)
        return -EEXIST;
    int r = check_parent(path, uid);
    if (r)
        return r;
    const char *rel;
    struct vfs_mount *m = find_mount(path, &rel);
    return m ? m->ops->mkdir(m, rel, uid) : -ENOENT;
}

static int is_mount_point(const char *path) {
    for (int i = 0; i < MAX_MOUNTS; i++)
        if (mounts[i].used && strcmp(mounts[i].target, path) == 0)
            return 1;
    return 0;
}

int vfs_unlink(const char *path, uint32_t uid) {
    struct dirent st;
    int r = vfs_stat(path, &st);
    if (r)
        return r;
    if (is_mount_point(path))
        return -EBUSY;
    r = check_parent(path, uid);
    if (r)
        return r;
    const char *rel;
    struct vfs_mount *m = find_mount(path, &rel);
    return m ? m->ops->unlink(m, rel) : -ENOENT;
}

int vfs_chown(const char *path, uint32_t owner, uint32_t uid) {
    if (uid != UID_ROOT)
        return -EPERM;
    const char *rel;
    struct vfs_mount *m = find_mount(path, &rel);
    if (!m)
        return -ENOENT;
    if (!m->ops->chown)
        return -EPERM;
    return m->ops->chown(m, rel, owner);
}

int vfs_chmod(const char *path, uint32_t mode, uint32_t uid) {
    struct dirent st;
    int r = vfs_stat(path, &st);
    if (r)
        return r;
    if (uid != UID_ROOT && st.uid != uid)
        return -EPERM;
    const char *rel;
    struct vfs_mount *m = find_mount(path, &rel);
    if (!m->ops->chmod)
        return -EPERM;
    return m->ops->chmod(m, rel, mode);
}

int vfs_mount(const char *source, const char *target, const char *type) {
    struct dirent st;
    if (strcmp(target, "/") != 0 && (vfs_stat(target, &st) || st.type != DT_DIR))
        return -ENOTDIR;
    mutex_lock(&mount_lock);
    int r = 0;
    struct vfs_mount *slot = 0;
    for (int i = 0; i < MAX_MOUNTS; i++) {
        if (mounts[i].used && strcmp(mounts[i].target, target) == 0)
            r = -EBUSY;
        if (!mounts[i].used && !slot)
            slot = &mounts[i];
    }
    if (!r && !slot)
        r = -ENOMEM;
    if (!r) {
        memset(slot, 0, sizeof *slot);
        if (strcmp(type, "ramfs") == 0 || strcmp(type, "tmpfs") == 0) {
            slot->ops = &ramfs_ops;
            slot->fs = ramfs_create();
            if (!slot->fs)
                r = -ENOMEM;
            else if (strcmp(type, "tmpfs") == 0)
                ramfs_ops.chmod(slot, "/", 0777);
        } else if (strcmp(type, "devfs") == 0) {
            slot->ops = &devfs_ops;
        } else if (strcmp(type, "proc") == 0) {
            slot->ops = &procfs_ops;
        } else if (strcmp(type, "fat32") == 0) {
            if (strcmp(source, "/dev/vda") != 0)
                r = -ENOENT;
            else if (fat_mounted())
                r = -EBUSY;
            else if (fat_mount())
                r = -EINVAL;
            slot->ops = &fat32_ops;
        } else if (strcmp(type, "ext2") == 0) {
            if (strcmp(source, "/dev/vda") != 0)
                r = -ENOENT;
            else
                r = ext2_mount();
            slot->ops = &ext2_ops;
        } else {
            r = -EINVAL;
        }
    }
    if (!r) {
        slot->used = 1;
        strncpy(slot->target, target, sizeof slot->target - 1);
        strncpy(slot->source, source, sizeof slot->source - 1);
        strncpy(slot->type, type, sizeof slot->type - 1);
    }
    mutex_unlock(&mount_lock);
    return r;
}

int vfs_umount(const char *target) {
    if (strcmp(target, "/") == 0)
        return -EBUSY;
    mutex_lock(&mount_lock);
    int r = -EINVAL;
    for (int i = 0; i < MAX_MOUNTS; i++) {
        struct vfs_mount *m = &mounts[i];
        if (!m->used || strcmp(m->target, target) != 0)
            continue;
        uint64_t n = strlen(target);
        int nested = 0;
        for (int j = 0; j < MAX_MOUNTS; j++)
            if (j != i && mounts[j].used && strncmp(mounts[j].target, target, n) == 0 && mounts[j].target[n] == '/')
                nested = 1;
        if (m->open_files || nested) {
            r = -EBUSY;
        } else {
            if (m->ops->unmount)
                m->ops->unmount(m);
            m->used = 0;
            r = 0;
        }
    }
    mutex_unlock(&mount_lock);
    return r;
}

int vfs_mount_info(int index, struct mount_info *out) {
    int n = 0;
    for (int i = 0; i < MAX_MOUNTS; i++) {
        if (!mounts[i].used)
            continue;
        if (n++ == index) {
            memset(out, 0, sizeof *out);
            strncpy(out->source, mounts[i].source, sizeof out->source - 1);
            strncpy(out->target, mounts[i].target, sizeof out->target - 1);
            strncpy(out->type, mounts[i].type, sizeof out->type - 1);
            return 1;
        }
    }
    return 0;
}

uint64_t vfs_used_bytes(void) {
    uint64_t total = 0;
    for (int i = 0; i < MAX_MOUNTS; i++)
        if (mounts[i].used && mounts[i].ops == &ramfs_ops)
            total += mounts[i].ops->used_bytes(&mounts[i]);
    return total;
}

void vfs_init(const void *initrd, uint64_t size) {
    vfs_mount("none", "/", "ramfs");
    void *root = mounts[0].fs;
    static const struct { const char *path; uint32_t mode, uid; } dirs[] = {
        { "/bin", 0755, UID_ROOT }, { "/boot", 0755, UID_ROOT }, { "/dev", 0755, UID_ROOT },
        { "/etc", 0755, UID_ROOT }, { "/home", 0755, UID_ROOT }, { "/home/rabeya100x", 0755, UID_USER },
        { "/home/rabeya100x/Desktop", 0755, UID_USER }, { "/home/rabeya100x/Documents", 0755, UID_USER },
        { "/home/rabeya100x/Downloads", 0755, UID_USER }, { "/home/rabeya100x/Music", 0755, UID_USER },
        { "/home/rabeya100x/Pictures", 0755, UID_USER }, { "/home/rabeya100x/Videos", 0755, UID_USER },
        { "/home/rabeya100x/Templates", 0755, UID_USER }, { "/home/rabeya100x/Public", 0755, UID_USER },
        { "/tmp", 0777, UID_ROOT },
        { "/disk", 0777, UID_ROOT }, { "/proc", 0555, UID_ROOT }, { "/root", 0700, UID_ROOT },
        { "/usr", 0755, UID_ROOT }, { "/usr/local", 0755, UID_USER },
        { "/usr/local/bin", 0755, UID_USER }, { "/var", 0755, UID_ROOT },
    };
    for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++)
        ramfs_mknod(root, dirs[i].path, DT_DIR, dirs[i].mode, dirs[i].uid, 0, 0);
    devfs_add("console", 0666, dev_console_ops());
    devfs_add("tty", 0666, dev_console_ops());
    devfs_add("null", 0666, dev_null_ops());
    devfs_add("zero", 0666, dev_zero_ops());
    devfs_add("random", 0444, dev_random_ops());
    devfs_add("urandom", 0444, dev_random_ops());

    int count = initrd ? initramfs_load(initrd, size) : 0;
    int files = 0;
    for (int i = 0; i < count; i++) {
        const struct tar_entry *e = initramfs_entry(i);
        char path[PATH_MAX];
        ksnprintf(path, sizeof path, "/%s", e->path);
        if (e->type == DT_DIR) {
            ramfs_mknod(root, path, DT_DIR, 0755, UID_ROOT, 0, 0);
            continue;
        }
        uint32_t mode = strncmp(path, "/bin/", 5) == 0 ? 0755 : 0644;
        if (ramfs_put(root, path, e->data, e->size, mode, UID_ROOT) == 0)
            files++;
    }
    static const struct { const char *path; uint32_t mode; } special[] = {
        { "/etc/shadow", 0600 }, { "/bin/su", 04755 }, { "/bin/passwd", 04755 },
    };
    for (unsigned i = 0; i < sizeof special / sizeof *special; i++)
        ramfs_ops.chmod(&mounts[0], special[i].path, special[i].mode);
    vfs_mount("tmpfs", "/tmp", "tmpfs");
    vfs_mount("devfs", "/dev", "devfs");
    vfs_mount("proc", "/proc", "proc");
    kprintf("[OK] Filesystem: VFS, ramfs root with %d files, tmpfs at /tmp, devfs at /dev, proc at /proc\n", files);
}

void vfs_mount_disk(void) {
    if (!blk_present())
        return;
    devfs_add("vda", 0600, dev_disk_ops());
    if (vfs_mount("/dev/vda", "/disk", "fat32") == 0)
        kprintf("[OK] Mounted /dev/vda (fat32) at /disk\n");
    else if (vfs_mount("/dev/vda", "/disk", "ext2") == 0)
        kprintf("[OK] Mounted /dev/vda (ext2) at /disk\n");
}

static int copy_file(const char *from, const char *to, uint32_t mode) {
    struct file *in = vfs_open(from, O_READ);
    if (!in)
        return -1;
    char *buf = kmalloc(8192);
    int64_t n = buf ? vfs_read(in, buf, 8192) : -1;
    vfs_close(in);
    struct file *out = n >= 0 ? vfs_open(to, O_CREATE | O_TRUNC | O_WRITE) : 0;
    int r = -1;
    if (out) {
        r = vfs_write(out, buf, n) == n ? 0 : -1;
        vfs_close(out);
        ramfs_ops.chmod(&mounts[0], to, mode);
    }
    kfree(buf);
    return r;
}

void vfs_load_installed(void) {
    static const struct { const char *name; uint32_t mode; } files[] = {
        { "passwd", 0644 }, { "group", 0644 }, { "shadow", 0600 }, { "config", 0644 },
    };
    struct dirent st;
    if (vfs_stat("/disk/x86_64-os/etc", &st) || st.type != DT_DIR)
        return;
    int n = 0;
    for (unsigned i = 0; i < sizeof files / sizeof *files; i++) {
        char from[PATH_MAX], to[PATH_MAX];
        ksnprintf(from, sizeof from, "/disk/x86_64-os/etc/%s", files[i].name);
        ksnprintf(to, sizeof to, "/etc/%s", files[i].name);
        if (copy_file(from, to, files[i].mode) == 0)
            n++;
    }
    kprintf("[OK] Installed system: %d settings files loaded from /disk\n", n);
}
