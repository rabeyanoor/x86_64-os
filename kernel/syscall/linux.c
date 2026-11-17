#include <kernel/syscall.h>
#include <kernel/printk.h>
#include <process/process.h>
#include <process/scheduler.h>
#include <process/signal.h>
#include <fs/vfs.h>
#include <mm/mmap.h>
#include <mm/vmm.h>
#include <mm/heap.h>
#include <drivers/timer.h>
#include <drivers/rtc.h>
#include <sync/futex.h>
#include <lib/string.h>
#include <uapi/abi.h>
#include <arch/smp.h>

#define L_O_ACCMODE  3
#define L_O_CREAT    0100
#define L_O_TRUNC    01000
#define L_O_APPEND   02000
#define L_O_DIRECTORY 0200000
#define AT_FDCWD     (-100)
#define AT_EMPTY_PATH 0x1000

#define S_IFDIR 0040000
#define S_IFCHR 0020000
#define S_IFREG 0100000
#define S_IFIFO 0010000

struct linux_stat {
    uint64_t dev, ino, nlink;
    uint32_t mode, uid, gid, pad;
    uint64_t rdev;
    int64_t size, blksize, blocks;
    uint64_t atime, atime_ns, mtime, mtime_ns, ctime, ctime_ns;
    int64_t reserved[3];
};

struct linux_timespec {
    int64_t sec, nsec;
};

struct iovec {
    uint64_t base, len;
};

struct dir_handle {
    char path[PATH_MAX];
};

static uint64_t warned[8];

static struct process *cur(void) {
    return process_current();
}

static struct file *fd_get(int64_t fd) {
    return fd >= 0 && fd < MAX_FDS ? cur()->fds[fd] : 0;
}

static int64_t call(int nr, struct syscall_frame *f, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e) {
    struct syscall_frame g = *f;
    g.rdi = a;
    g.rsi = b;
    g.rdx = c;
    g.r10 = d;
    g.r8 = e;
    return syscall_table[nr](&g);
}

static void dir_close(struct file *f) {
    kfree(f->priv);
    f->priv = 0;
}

static const struct file_ops dir_ops = { 0, 0, dir_close, 0, 0 };

static int is_tty(struct file *f) {
    return f->ops == dev_console_ops();
}

static int path_at(int64_t dirfd, uint64_t upath, char *out) {
    char tmp[PATH_MAX];
    int r = user_string(upath, tmp, sizeof tmp);
    if (r)
        return r;
    if (tmp[0] != '/' && dirfd != AT_FDCWD) {
        struct file *d = fd_get(dirfd);
        if (!d || d->ops != &dir_ops)
            return -EBADF;
        return vfs_resolve(((struct dir_handle *)d->priv)->path, tmp, out);
    }
    return vfs_resolve(cur()->cwd, tmp, out);
}

static int install(struct file *file) {
    struct process *p = cur();
    for (int fd = 0; fd < MAX_FDS; fd++)
        if (!p->fds[fd]) {
            p->fds[fd] = file;
            return fd;
        }
    vfs_close(file);
    return -EMFILE;
}

static int64_t open_path(const char *path, int64_t lflags) {
    struct dirent st;
    if (vfs_stat(path, &st) == 0 && st.type == DT_DIR) {
        if ((lflags & L_O_ACCMODE) != 0)
            return -EISDIR;
        struct file *f = file_alloc();
        struct dir_handle *h = kmalloc(sizeof *h);
        if (!f || !h) {
            file_free(f);
            kfree(h);
            return -ENOMEM;
        }
        strcpy(h->path, path);
        f->ops = &dir_ops;
        f->priv = h;
        f->readable = 1;
        f->refs = 1;
        return install(f);
    }
    if (lflags & L_O_DIRECTORY)
        return vfs_stat(path, &st) ? -ENOENT : -ENOTDIR;
    int flags = O_READ;
    if ((lflags & L_O_ACCMODE) != 0)
        flags |= O_WRITE;
    if (lflags & L_O_CREAT)
        flags |= O_CREATE;
    if (lflags & L_O_TRUNC)
        flags |= O_TRUNC;
    if (lflags & L_O_APPEND)
        flags |= O_APPEND;
    struct file *f;
    int r = vfs_open_as(path, flags, cur()->uid, &f);
    if (r)
        return r;
    return install(f);
}

static void fill_stat(struct linux_stat *s, const struct dirent *d, uint64_t ino) {
    memset(s, 0, sizeof *s);
    s->dev = 1;
    s->ino = ino;
    s->nlink = 1;
    s->mode = (d->type == DT_DIR ? S_IFDIR : S_IFREG) | (d->mode & 07777);
    s->uid = s->gid = d->uid;
    s->size = (int64_t)d->size;
    s->blksize = 4096;
    s->blocks = ((int64_t)d->size + 511) / 512;
    s->atime = s->mtime = s->ctime = d->mtime;
}

static uint64_t hash(const char *s) {
    uint64_t h = 1469598103934665603ULL;
    while (*s)
        h = (h ^ (uint8_t)*s++) * 1099511628211ULL;
    return h ? h : 1;
}

static int64_t stat_path(const char *path, uint64_t ubuf) {
    struct dirent d;
    int r = vfs_stat(path, &d);
    if (r)
        return r;
    struct linux_stat s;
    fill_stat(&s, &d, hash(path));
    return copy_to_user(ubuf, &s, sizeof s);
}

static int64_t stat_fd(int64_t fd, uint64_t ubuf) {
    struct file *f = fd_get(fd);
    if (!f)
        return -EBADF;
    struct linux_stat s;
    memset(&s, 0, sizeof s);
    s.dev = 1;
    s.ino = (uint64_t)fd + 1;
    s.nlink = 1;
    s.blksize = 4096;
    if (f->ops == &dir_ops) {
        struct dirent d;
        if (vfs_stat(((struct dir_handle *)f->priv)->path, &d) == 0)
            fill_stat(&s, &d, hash(((struct dir_handle *)f->priv)->path));
    } else if (is_tty(f)) {
        s.mode = S_IFCHR | 0620;
        s.rdev = 0x8801;
    } else if (!f->ops->size) {
        s.mode = (f->mnt ? S_IFCHR : S_IFIFO) | 0666;
    } else {
        s.mode = S_IFREG | 0644;
        s.size = f->ops->size ? f->ops->size(f) : 0;
        s.blocks = (s.size + 511) / 512;
    }
    s.uid = s.gid = cur()->uid;
    return copy_to_user(ubuf, &s, sizeof s);
}

static int64_t getdents(int64_t fd, uint64_t ubuf, uint64_t len) {
    struct file *f = fd_get(fd);
    if (!f)
        return -EBADF;
    if (f->ops != &dir_ops)
        return -ENOTDIR;
    const char *path = ((struct dir_handle *)f->priv)->path;
    uint64_t used = 0;
    for (;;) {
        struct dirent d;
        if (vfs_readdir(path, f->pos, &d) != 1)
            break;
        uint64_t name = strlen(d.name);
        uint64_t rec = (19 + name + 1 + 7) & ~7ULL;
        if (used + rec > len) {
            if (!used)
                return -EINVAL;
            break;
        }
        uint8_t ent[96];
        memset(ent, 0, sizeof ent);
        uint64_t ino = f->pos + 2, off = f->pos + 1;
        uint16_t reclen = (uint16_t)rec;
        memcpy(ent, &ino, 8);
        memcpy(ent + 8, &off, 8);
        memcpy(ent + 16, &reclen, 2);
        ent[18] = d.type == DT_DIR ? 4 : 8;
        memcpy(ent + 19, d.name, name + 1);
        if (copy_to_user(ubuf + used, ent, rec))
            return -EFAULT;
        used += rec;
        f->pos++;
    }
    return (int64_t)used;
}

static int64_t rw_vector(struct syscall_frame *f, int nr) {
    uint64_t count = f->rdx;
    if (count > 64)
        return -EINVAL;
    int64_t total = 0;
    for (uint64_t i = 0; i < count; i++) {
        struct iovec v;
        if (copy_from_user(&v, f->rsi + i * sizeof v, sizeof v))
            return -EFAULT;
        if (!v.len)
            continue;
        int64_t r = call(nr, f, f->rdi, v.base, v.len, 0, 0);
        if (r < 0)
            return total ? total : r;
        total += r;
        if ((uint64_t)r < v.len)
            break;
    }
    return total;
}

static int64_t positioned(struct syscall_frame *f, int nr) {
    struct file *file = fd_get(f->rdi);
    if (!file)
        return -EBADF;
    uint64_t saved = file->pos;
    int64_t r = vfs_seek(file, (int64_t)f->r10, 0);
    if (r < 0)
        return r;
    r = call(nr, f, f->rdi, f->rsi, f->rdx, 0, 0);
    file->pos = saved;
    return r;
}

static int64_t sendfile(struct syscall_frame *f) {
    struct file *out = fd_get(f->rdi), *in = fd_get(f->rsi);
    if (!out || !in)
        return -EBADF;
    uint64_t saved = in->pos;
    int64_t start = 0;
    if (f->rdx) {
        if (copy_from_user(&start, f->rdx, sizeof start))
            return -EFAULT;
        int64_t r = vfs_seek(in, start, 0);
        if (r < 0)
            return r;
    }
    uint8_t *buf = kmalloc(4096);
    if (!buf)
        return -ENOMEM;
    int64_t total = 0;
    while ((uint64_t)total < f->r10) {
        uint64_t want = f->r10 - (uint64_t)total < 4096 ? f->r10 - (uint64_t)total : 4096;
        int64_t got = vfs_read(in, buf, want);
        if (got <= 0) {
            if (got < 0 && !total)
                total = got;
            break;
        }
        int64_t put = vfs_write(out, buf, (uint64_t)got);
        if (put < 0) {
            if (!total)
                total = put;
            break;
        }
        total += put;
        if (put < got)
            break;
    }
    kfree(buf);
    if (f->rdx) {
        int64_t end = start + (total > 0 ? total : 0);
        in->pos = saved;
        copy_to_user(f->rdx, &end, sizeof end);
    }
    return total;
}

static int status_for_linux(int s) {
    if ((s & 0x7FFFFF00) == WSTOP_MARK)
        return (s & 0xFF) << 8 | 0x7F;
    if (s == WCONT_MARK)
        return 0xFFFF;
    if (s >= 0)
        return (s & 0xFF) << 8;
    if (s == -9)
        return SIGKILL;
    if (s <= -128) {
        int vector = -128 - s;
        return vector == 0 || vector == 16 || vector == 19 ? SIGFPE : vector == 6 ? SIGILL : SIGSEGV;
    }
    return (s & 0xFF) << 8;
}

static int64_t wait_child(int64_t pid, uint64_t ustatus, int64_t options) {
    int status = 0;
    if (ustatus && !user_check(ustatus, sizeof(int), 1))
        return -EFAULT;
    int r = process_wait((int)pid, &status, (int)options);
    if (r > 0 && ustatus) {
        int s = status_for_linux(status);
        copy_to_user(ustatus, &s, sizeof s);
    }
    return r;
}

static int64_t uname(uint64_t ubuf) {
    char u[6][65];
    memset(u, 0, sizeof u);
    strcpy(u[0], "x86_64-os");
    strcpy(u[1], "x86_64-os");
    strcpy(u[2], "6.1.0-x86_64-os");
    strcpy(u[3], KERNEL_VERSION);
    strcpy(u[4], "x86_64");
    strcpy(u[5], "(none)");
    return copy_to_user(ubuf, u, sizeof u);
}

static int64_t clock_get(int64_t clock, uint64_t uts) {
    struct linux_timespec ts;
    uint64_t ms = uptime_ms();
    if (clock == 0 || clock == 5 || clock == 8 || clock == 11) {
        ts.sec = time_now();
        ts.nsec = (int64_t)(ms % 1000) * 1000000;
    } else {
        if (clock == 2 || clock == 3)
            ms = thread_current()->ticks * 1000 / PIT_HZ;
        ts.sec = (int64_t)(ms / 1000);
        ts.nsec = (int64_t)(ms % 1000) * 1000000;
    }
    return copy_to_user(uts, &ts, sizeof ts);
}

static int64_t nap(uint64_t ureq) {
    struct linux_timespec ts;
    if (copy_from_user(&ts, ureq, sizeof ts))
        return -EFAULT;
    if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000)
        return -EINVAL;
    uint64_t ms = (uint64_t)ts.sec * 1000 + (uint64_t)(ts.nsec + 999999) / 1000000;
    uint64_t end = uptime_ms() + ms;
    while (uptime_ms() < end) {
        if (thread_killed(thread_current()))
            return -EINTR;
        sleep(end - uptime_ms());
    }
    return 0;
}

static int64_t random_fill(uint64_t ubuf, uint64_t len) {
    static uint64_t state = 0x853C49E6748FEA9BULL;
    uint8_t chunk[64];
    uint64_t done = 0;
    while (done < len) {
        uint32_t lo, hi;
        asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
        for (int i = 0; i < 64; i += 8) {
            state ^= ((uint64_t)hi << 32 | lo) + (uint64_t)i;
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            memcpy(chunk + i, &state, 8);
        }
        uint64_t n = len - done < 64 ? len - done : 64;
        if (copy_to_user(ubuf + done, chunk, n))
            return -EFAULT;
        done += n;
    }
    return (int64_t)len;
}

static int64_t sigaction(struct syscall_frame *f) {
    int sig = (int)f->rdi;
    if (f->rdx) {
        uint64_t zero[4] = { 0, 0, 0, 0 };
        if (copy_to_user(f->rdx, zero, sizeof zero))
            return -EFAULT;
    }
    if (!f->rsi)
        return sig > 0 && sig < NSIG ? 0 : -EINVAL;
    uint64_t act[4];
    if (copy_from_user(act, f->rsi, sizeof act))
        return -EFAULT;
    if (sig >= NSIG)
        return 0;
    return signal_action(sig, act[0], act[2]);
}

static int64_t sigprocmask(struct syscall_frame *f) {
    int64_t old = 0;
    if (f->rsi) {
        uint64_t set;
        if (copy_from_user(&set, f->rsi, sizeof set))
            return -EFAULT;
        old = signal_mask((int)f->rdi, (uint32_t)(set << 1));
    } else {
        old = signal_mask(SIG_BLOCK, 0);
    }
    if (old < 0)
        return old;
    if (f->rdx) {
        uint64_t o = (uint64_t)((uint32_t)old >> 1);
        if (copy_to_user(f->rdx, &o, sizeof o))
            return -EFAULT;
    }
    return 0;
}

static int64_t ioctl(struct syscall_frame *f) {
    struct file *file = fd_get(f->rdi);
    if (!file)
        return -EBADF;
    int tty = is_tty(file);
    if (f->rsi == 0x5413 && tty) {
        uint16_t ws[4] = { 26, 80, 0, 0 };
        return copy_to_user(f->rdx, ws, sizeof ws);
    }
    if (f->rsi == 0x5401 && tty) {
        uint8_t t[60];
        memset(t, 0, sizeof t);
        t[12] = 0x0B;
        return copy_to_user(f->rdx, t, sizeof t);
    }
    if ((f->rsi == 0x5402 || f->rsi == 0x5403 || f->rsi == 0x5404) && tty)
        return 0;
    if (f->rsi == 0x540F && tty)
        return copy_to_user(f->rdx, &cur()->pgid, sizeof(int));
    return -ENOTTY;
}

static int64_t fcntl(struct syscall_frame *f) {
    struct file *file = fd_get(f->rdi);
    if (!file)
        return -EBADF;
    switch (f->rsi) {
    case 0:
    case 1030: {
        struct process *p = cur();
        for (int fd = (int)f->rdx; fd >= 0 && fd < MAX_FDS; fd++)
            if (!p->fds[fd]) {
                p->fds[fd] = vfs_dup(file);
                return fd;
            }
        return -EMFILE;
    }
    case 1:
    case 2:
    case 4:
        return 0;
    case 3:
        return file->writable ? (file->readable ? 2 : 1) : 0;
    }
    return -EINVAL;
}

static int64_t brk(uint64_t want) {
    struct process *p = cur();
    if (want >= p->heap_start && want < MMAP_BASE && want - p->heap_start <= 512UL * 1024 * 1024)
        p->brk = want;
    return (int64_t)p->brk;
}

static int64_t mmap(struct syscall_frame *f) {
    if (!(f->r10 & MAP_ANONYMOUS))
        return -ENODEV;
    return mm_map(cur(), f->rdi, f->rsi, (int)f->rdx, (int)(f->r10 & (MAP_SHARED | MAP_PRIVATE | MAP_FIXED | MAP_ANONYMOUS)));
}

static int64_t arch_prctl(struct syscall_frame *f) {
    if (f->rdi == 0x1002) {
        if (f->rsi >= USER_TOP)
            return -EPERM;
        thread_set_fs(thread_current(), f->rsi);
        return 0;
    }
    if (f->rdi == 0x1003)
        return copy_to_user(f->rsi, &thread_current()->fs_base, sizeof(uint64_t));
    return -EINVAL;
}

static int64_t limits(struct syscall_frame *f, uint64_t uold) {
    (void)f;
    if (uold) {
        uint64_t lim[2] = { ~0ULL, ~0ULL };
        return copy_to_user(uold, lim, sizeof lim);
    }
    return 0;
}

static int64_t unsupported(uint64_t nr) {
    if (nr < 512 && !(warned[nr / 64] & (1ULL << (nr % 64)))) {
        warned[nr / 64] |= 1ULL << (nr % 64);
        kprintf("[linux] %s: system call %lu is not supported\n", cur()->name, nr);
    }
    return -ENOSYS;
}

int64_t linux_syscall(struct syscall_frame *f) {
    uint64_t nr = f->rax;
    char path[PATH_MAX];
    int64_t r;
    switch (nr) {
    case 0: return call(SYS_READ, f, f->rdi, f->rsi, f->rdx, 0, 0);
    case 1: return call(SYS_WRITE, f, f->rdi, f->rsi, f->rdx, 0, 0);
    case 2:
        r = path_at(AT_FDCWD, f->rdi, path);
        return r ? r : open_path(path, (int64_t)f->rsi);
    case 257:
        r = path_at((int64_t)f->rdi, f->rsi, path);
        return r ? r : open_path(path, (int64_t)f->rdx);
    case 3: return call(SYS_CLOSE, f, f->rdi, 0, 0, 0, 0);
    case 4:
    case 6:
        r = path_at(AT_FDCWD, f->rdi, path);
        return r ? r : stat_path(path, f->rsi);
    case 5: return stat_fd((int64_t)f->rdi, f->rsi);
    case 262: {
        char tmp[2] = "";
        if ((f->r10 & AT_EMPTY_PATH) && (user_string(f->rsi, tmp, sizeof tmp) == 0 && !tmp[0]))
            return stat_fd((int64_t)f->rdi, f->rdx);
        r = path_at((int64_t)f->rdi, f->rsi, path);
        return r ? r : stat_path(path, f->rdx);
    }
    case 7: return call(SYS_POLL, f, f->rdi, f->rsi, f->rdx, 0, 0);
    case 8: return call(SYS_LSEEK, f, f->rdi, f->rsi, f->rdx, 0, 0);
    case 9: return mmap(f);
    case 10: return call(SYS_MPROTECT, f, f->rdi, f->rsi, f->rdx, 0, 0);
    case 11: return call(SYS_MUNMAP, f, f->rdi, f->rsi, 0, 0, 0);
    case 12: return brk(f->rdi);
    case 13: return sigaction(f);
    case 14: return sigprocmask(f);
    case 15: return syscall_table[SYS_SIGRETURN](f);
    case 16: return ioctl(f);
    case 17: return positioned(f, SYS_READ);
    case 18: return positioned(f, SYS_WRITE);
    case 19: return rw_vector(f, SYS_READ);
    case 20: return rw_vector(f, SYS_WRITE);
    case 21:
    case 269: {
        int64_t dirfd = nr == 21 ? AT_FDCWD : (int64_t)f->rdi;
        r = path_at(dirfd, nr == 21 ? f->rdi : f->rsi, path);
        struct dirent d;
        return r ? r : vfs_stat(path, &d);
    }
    case 22:
    case 293: return call(SYS_PIPE, f, f->rdi, 0, 0, 0, 0);
    case 24: return call(SYS_YIELD, f, 0, 0, 0, 0, 0);
    case 28: return 0;
    case 32: return call(SYS_DUP, f, f->rdi, 0, 0, 0, 0);
    case 33:
    case 292:
        if (nr == 292 && f->rdi == f->rsi)
            return -EINVAL;
        return call(SYS_DUP2, f, f->rdi, f->rsi, 0, 0, 0);
    case 35: return nap(f->rdi);
    case 230: return nap(f->rdx);
    case 39: return cur()->pid;
    case 40: return sendfile(f);
    case 56:
        if ((f->rdi & 0x100) || (f->rdi & 0xFF) != SIGCHLD)
            return unsupported(nr);
        return process_fork(f);
    case 57:
    case 58: return process_fork(f);
    case 59: return syscall_table[SYS_EXECVE](f);
    case 60:
    case 231: process_exit((int)(f->rdi & 0xFF));
    case 61: return wait_child((int64_t)(int)f->rdi, f->rsi, (int64_t)f->rdx);
    case 62: return call(SYS_KILL, f, f->rdi, f->rsi, 0, 0, 0);
    case 63: return uname(f->rdi);
    case 72: return fcntl(f);
    case 79: {
        r = call(SYS_GETCWD, f, f->rdi, f->rsi, 0, 0, 0);
        return r < 0 ? r : r + 1;
    }
    case 80: return call(SYS_CHDIR, f, f->rdi, 0, 0, 0, 0);
    case 83: return call(SYS_MKDIR, f, f->rdi, 0, 0, 0, 0);
    case 258:
        r = path_at((int64_t)f->rdi, f->rsi, path);
        return r ? r : vfs_mkdir(path, cur()->uid);
    case 84:
    case 87: return call(SYS_UNLINK, f, f->rdi, 0, 0, 0, 0);
    case 263:
        r = path_at((int64_t)f->rdi, f->rsi, path);
        return r ? r : vfs_unlink(path, cur()->uid);
    case 89:
    case 267: return -EINVAL;
    case 90: return call(SYS_CHMOD, f, f->rdi, f->rsi, 0, 0, 0);
    case 92: return call(SYS_CHOWN, f, f->rdi, f->rsi, 0, 0, 0);
    case 95: return 022;
    case 96: {
        uint64_t tv[2] = { time_now(), uptime_ms() % 1000 * 1000 };
        return f->rdi ? copy_to_user(f->rdi, tv, sizeof tv) : 0;
    }
    case 97: return limits(f, f->rsi);
    case 302: return limits(f, f->r10);
    case 102: return cur()->ruid;
    case 104:
    case 108: return cur()->uid;
    case 107: return cur()->uid;
    case 105:
    case 106: return cur()->uid == UID_ROOT || f->rdi == cur()->uid ? 0 : -EPERM;
    case 109: return call(SYS_SETPGID, f, f->rdi, f->rsi, 0, 0, 0);
    case 110: return cur()->ppid;
    case 111: return cur()->pgid;
    case 112: return call(SYS_SETSID, f, 0, 0, 0, 0, 0);
    case 121: return call(SYS_GETPGID, f, f->rdi, 0, 0, 0, 0);
    case 124: return call(SYS_GETSID, f, f->rdi, 0, 0, 0, 0);
    case 131: return 0;
    case 158: return arch_prctl(f);
    case 186: return thread_current()->tid ? thread_current()->tid : cur()->pid;
    case 201: {
        int64_t t = time_now();
        if (f->rdi && copy_to_user(f->rdi, &t, sizeof t))
            return -EFAULT;
        return t;
    }
    case 202:
        if ((f->rsi & 127) == 0)
            return futex_wait(f->rdi, (uint32_t)f->rdx, 0);
        if ((f->rsi & 127) == 1)
            return futex_wake(f->rdi, f->rdx);
        return -ENOSYS;
    case 203: return 0;
    case 204: {
        uint64_t mask = 0;
        for (int i = 0; i < cpu_online_count() && i < 64; i++)
            mask |= 1ULL << i;
        if (f->rsi < sizeof mask)
            return -EINVAL;
        return copy_to_user(f->rdx, &mask, sizeof mask) ? -EFAULT : (int64_t)sizeof mask;
    }
    case 217: return getdents((int64_t)f->rdi, f->rsi, f->rdx);
    case 218: return cur()->pid;
    case 228: return clock_get((int64_t)f->rdi, f->rsi);
    case 229: {
        struct linux_timespec res = { 0, 1000000 };
        return f->rsi ? copy_to_user(f->rsi, &res, sizeof res) : 0;
    }
    case 234: return call(SYS_KILL, f, f->rsi, f->rdx, 0, 0, 0);
    case 273: return 0;
    case 318: return random_fill(f->rdi, f->rsi);
    case 332:
    case 334: return -ENOSYS;
    }
    return unsupported(nr);
}
