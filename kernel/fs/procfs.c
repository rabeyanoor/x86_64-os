#include <fs/procfs.h>
#include <process/process.h>
#include <kernel/syscall.h>
#include <drivers/timer.h>
#include <arch/cpu.h>
#include <mm/pmm.h>
#include <mm/heap.h>
#include <stdarg.h>
#include <mm/page_fault.h>
#include <lib/string.h>
#include <lib/printf.h>
#include <kernel/printk.h>

#define TEXT_MAX 16384
#define PROC_MAX 64

struct text {
    uint64_t len;
    char data[TEXT_MAX];
};

static const char *const top_files[] = { "version", "uptime", "meminfo", "mounts", "cpuinfo", "kmsg" };
#define TOP_FILES (int)(sizeof top_files / sizeof *top_files)

static const char *const state_names[] = {
    "N (new)", "R (ready)", "R (running)", "S (blocked)", "S (sleeping)", "Z (zombie)", "T (stopped)",
};

static void add(struct text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void add(struct text *t, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = kvsnprintf(t->data + t->len, TEXT_MAX - t->len, fmt, ap);
    va_end(ap);
    if (n > 0)
        t->len = t->len + n < TEXT_MAX ? t->len + n : TEXT_MAX - 1;
}

static int find_proc(int pid, struct proc_info *out) {
    struct proc_info *list = kmalloc(sizeof *list * PROC_MAX);
    if (!list)
        return 0;
    int n = process_list(list, PROC_MAX), found = 0;
    for (int i = 0; i < n && !found; i++)
        if (list[i].pid == pid && list[i].state != PROC_TERMINATED) {
            *out = list[i];
            found = 1;
        }
    kfree(list);
    return found;
}

static int parse_pid(const char *s, const char **rest) {
    if (strncmp(s, "self", 4) == 0 && (s[4] == 0 || s[4] == '/')) {
        *rest = s + 4;
        return process_current() ? process_current()->pid : -1;
    }
    if (*s < '0' || *s > '9')
        return -1;
    int pid = 0;
    while (*s >= '0' && *s <= '9')
        pid = pid * 10 + (*s++ - '0');
    if (*s && *s != '/')
        return -1;
    *rest = s;
    return pid;
}

enum { NODE_NONE, NODE_ROOT, NODE_TOP, NODE_PIDDIR, NODE_STATUS };

static int classify(const char *path, int *which) {
    if (strcmp(path, "/") == 0)
        return NODE_ROOT;
    const char *name = path + 1;
    for (int i = 0; i < TOP_FILES; i++)
        if (strcmp(name, top_files[i]) == 0) {
            *which = i;
            return NODE_TOP;
        }
    const char *rest;
    int pid = parse_pid(name, &rest);
    struct proc_info info;
    if (pid < 0 || !find_proc(pid, &info))
        return NODE_NONE;
    *which = pid;
    if (*rest == 0)
        return NODE_PIDDIR;
    if (strcmp(rest, "/status") == 0)
        return NODE_STATUS;
    return NODE_NONE;
}

static void gen_top(int which, struct text *t) {
    if (which == 0) {
        add(t, "x86_64-os version %s x86_64\n", KERNEL_VERSION);
    } else if (which == 1) {
        uint64_t ms = uptime_ms();
        add(t, "%llu.%02llu\n", (unsigned long long)(ms / 1000), (unsigned long long)(ms % 1000 / 10));
    } else if (which == 2) {
        uint64_t total = pmm_total_pages() * PAGE_SIZE / 1024, free = pmm_free_pages() * PAGE_SIZE / 1024;
        add(t, "MemTotal: %llu kB\n", (unsigned long long)total);
        add(t, "MemFree: %llu kB\n", (unsigned long long)free);
        add(t, "MemUsed: %llu kB\n", (unsigned long long)(total - free));
        add(t, "HeapSize: %llu kB\n", (unsigned long long)(heap_size() / 1024));
        add(t, "HeapUsed: %llu kB\n", (unsigned long long)(heap_used() / 1024));
        add(t, "PageSize: %llu\n", (unsigned long long)PAGE_SIZE);
        add(t, "PageFaults: %llu\n", (unsigned long long)page_faults_handled());
    } else if (which == 3) {
        struct mount_info mi;
        for (int i = 0; vfs_mount_info(i, &mi); i++)
            add(t, "%s %s %s\n", mi.source, mi.target, mi.type);
    } else if (which == 4) {
        char cpu[64];
        cpu_brand(cpu, sizeof cpu);
        add(t, "processor: 0\nmodel name: %s\n", cpu);
    } else {
        t->len = klog_copy(t->data, TEXT_MAX);
    }
}

static void gen_status(int pid, struct text *t) {
    struct proc_info p;
    if (!find_proc(pid, &p))
        return;
    add(t, "Name: %s\n", p.name);
    add(t, "State: %s\n", p.state >= 0 && p.state <= PROC_STOPPED ? state_names[p.state] : "?");
    add(t, "Pid: %d\nPPid: %d\nPgid: %d\nSid: %d\n", p.pid, p.ppid, p.pgid, p.sid);
    add(t, "Uid: %d\nPriority: %d\nThreads: %d\n", p.uid, p.priority, p.threads);
    add(t, "VmRSS: %llu kB\n", (unsigned long long)p.mem_kb);
    add(t, "CpuTime: %llu ms\n", (unsigned long long)p.cpu_ms);
}

static int64_t text_read(struct file *f, void *buf, uint64_t n) {
    struct text *t = f->priv;
    if (f->pos >= t->len)
        return 0;
    if (n > t->len - f->pos)
        n = t->len - f->pos;
    memcpy(buf, t->data + f->pos, n);
    f->pos += n;
    return n;
}

static int64_t text_size(struct file *f) {
    return ((struct text *)f->priv)->len;
}

static void text_close(struct file *f) {
    kfree(f->priv);
}

static const struct file_ops text_ops = { text_read, 0, text_close, text_size, 0 };

static int p_open(struct vfs_mount *m, const char *path, int flags, uint32_t uid, struct file *f) {
    (void)m;
    (void)uid;
    int which = 0, kind = classify(path, &which);
    if (kind == NODE_NONE)
        return (flags & O_CREATE) ? -EPERM : -ENOENT;
    if (kind == NODE_ROOT || kind == NODE_PIDDIR)
        return -EISDIR;
    if (flags & (O_WRITE | O_CREATE | O_TRUNC | O_APPEND))
        return -EACCES;
    struct text *t = kzalloc(sizeof *t);
    if (!t)
        return -ENOMEM;
    if (kind == NODE_TOP)
        gen_top(which, t);
    else
        gen_status(which, t);
    f->ops = &text_ops;
    f->priv = t;
    return 0;
}

static void entry(struct dirent *out, const char *name, int dir, uint32_t uid) {
    memset(out, 0, sizeof *out);
    strncpy(out->name, name, sizeof out->name - 1);
    out->type = dir ? DT_DIR : DT_FILE;
    out->mode = dir ? 0555 : 0444;
    out->uid = uid;
}

static int p_stat(struct vfs_mount *m, const char *path, struct dirent *out) {
    (void)m;
    int which = 0, kind = classify(path, &which);
    struct proc_info info;
    char name[16];
    switch (kind) {
    case NODE_ROOT:
        entry(out, "proc", 1, UID_ROOT);
        return 0;
    case NODE_TOP:
        entry(out, top_files[which], 0, UID_ROOT);
        return 0;
    case NODE_PIDDIR:
        ksnprintf(name, sizeof name, "%d", which);
        entry(out, name, 1, find_proc(which, &info) ? (uint32_t)info.uid : UID_ROOT);
        return 0;
    case NODE_STATUS:
        entry(out, "status", 0, find_proc(which, &info) ? (uint32_t)info.uid : UID_ROOT);
        return 0;
    }
    return -ENOENT;
}

static int p_readdir(struct vfs_mount *m, const char *path, uint64_t index, struct dirent *out) {
    (void)m;
    int which = 0, kind = classify(path, &which);
    if (kind == NODE_NONE)
        return -ENOENT;
    if (kind == NODE_TOP || kind == NODE_STATUS)
        return -ENOTDIR;
    if (kind == NODE_PIDDIR) {
        if (index > 0)
            return 0;
        entry(out, "status", 0, UID_ROOT);
        return 1;
    }
    if (index < (uint64_t)TOP_FILES) {
        entry(out, top_files[index], 0, UID_ROOT);
        return 1;
    }
    if (index == (uint64_t)TOP_FILES) {
        entry(out, "self", 1, UID_ROOT);
        return 1;
    }
    struct proc_info *list = kmalloc(sizeof *list * PROC_MAX);
    if (!list)
        return -ENOMEM;
    int n = process_list(list, PROC_MAX), r = 0;
    uint64_t want = index - TOP_FILES - 1;
    for (int i = 0; i < n; i++) {
        if (list[i].state == PROC_TERMINATED)
            continue;
        if (want-- == 0) {
            char name[16];
            ksnprintf(name, sizeof name, "%d", list[i].pid);
            entry(out, name, 1, (uint32_t)list[i].uid);
            r = 1;
            break;
        }
    }
    kfree(list);
    return r;
}

static int p_refuse(struct vfs_mount *m, const char *path) {
    (void)m;
    (void)path;
    return -EPERM;
}

static int p_mkdir(struct vfs_mount *m, const char *path, uint32_t uid) {
    (void)uid;
    return p_refuse(m, path);
}

const struct fs_ops procfs_ops = {
    .open = p_open, .stat = p_stat, .readdir = p_readdir,
    .mkdir = p_mkdir, .unlink = p_refuse,
};
