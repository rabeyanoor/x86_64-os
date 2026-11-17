#include <arch/smp.h>
#include <process/signal.h>
#include <kernel/syscall.h>
#include <kernel/boot_info.h>
#include <process/process.h>
#include <process/scheduler.h>
#include <fs/vfs.h>
#include <fs/fat32.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <mm/heap.h>
#include <mm/mmap.h>
#include <mm/page_fault.h>
#include <drivers/timer.h>
#include <arch/power.h>
#include <arch/cpu.h>
#include <lib/string.h>
#include <net/net.h>
#include <gui/window_manager.h>
#include <gui/notification.h>
#include <sync/umutex.h>
#include <sync/futex.h>
#include <drivers/usb.h>
#include <drivers/tty.h>

#define MAX_PROCS 64

static struct process *cur(void) {
    return process_current();
}

static struct file *get_fd(int64_t fd) {
    if (fd < 0 || fd >= MAX_FDS)
        return 0;
    return cur()->fds[fd];
}

static int user_path(uint64_t addr, char *out) {
    char tmp[PATH_MAX];
    int r = user_string(addr, tmp, sizeof tmp);
    if (r)
        return r;
    return vfs_resolve(cur()->cwd, tmp, out);
}

static int copy_argv(uint64_t uargv, char **args, int *argc) {
    *argc = 0;
    while (uargv) {
        uint64_t s;
        if (copy_from_user(&s, uargv + *argc * 8, 8))
            return -EFAULT;
        if (!s)
            return 0;
        if (*argc >= MAX_ARGS)
            return -EINVAL;
        args[*argc] = kmalloc(PATH_MAX);
        if (!args[*argc])
            return -ENOMEM;
        (*argc)++;
        if (user_string(s, args[*argc - 1], PATH_MAX))
            return -EFAULT;
    }
    return 0;
}

static void free_argv(char **args, int argc) {
    for (int i = 0; i < argc; i++)
        kfree(args[i]);
}

static int64_t sys_read(struct syscall_frame *f) {
    struct file *file = get_fd(f->rdi);
    if (!file)
        return -EBADF;
    if (!user_check(f->rsi, f->rdx, 1))
        return -EFAULT;
    return vfs_read(file, (void *)f->rsi, f->rdx);
}

static int64_t sys_write(struct syscall_frame *f) {
    struct file *file = get_fd(f->rdi);
    if (!file)
        return -EBADF;
    if (!user_check(f->rsi, f->rdx, 0))
        return -EFAULT;
    int64_t r = vfs_write(file, (const void *)f->rsi, f->rdx);
    if (r == -EPIPE)
        signal_send(cur(), SIGPIPE);
    return r;
}

static int64_t sys_open(struct syscall_frame *f) {
    char path[PATH_MAX];
    int r = user_path(f->rdi, path);
    if (r)
        return r;
    struct process *p = cur();
    for (int fd = 0; fd < MAX_FDS; fd++) {
        if (p->fds[fd])
            continue;
        struct file *file;
        r = vfs_open_as(path, (int)f->rsi, p->uid, &file);
        if (r)
            return r;
        p->fds[fd] = file;
        return fd;
    }
    return -EMFILE;
}

static int64_t sys_close(struct syscall_frame *f) {
    if (!get_fd(f->rdi))
        return -EBADF;
    vfs_close(cur()->fds[f->rdi]);
    cur()->fds[f->rdi] = 0;
    return 0;
}

static int free_fd(struct process *p) {
    for (int fd = 0; fd < MAX_FDS; fd++)
        if (!p->fds[fd])
            return fd;
    return -EMFILE;
}

static int64_t sys_dup(struct syscall_frame *f) {
    struct file *file = get_fd(f->rdi);
    if (!file)
        return -EBADF;
    int fd = free_fd(cur());
    if (fd >= 0)
        cur()->fds[fd] = vfs_dup(file);
    return fd;
}

static int64_t sys_dup2(struct syscall_frame *f) {
    struct file *file = get_fd(f->rdi);
    int64_t to = f->rsi;
    if (!file || to < 0 || to >= MAX_FDS)
        return -EBADF;
    struct process *p = cur();
    if (p->fds[to] == file)
        return to;
    struct file *old = p->fds[to];
    p->fds[to] = vfs_dup(file);
    vfs_close(old);
    return to;
}

static int64_t sys_lseek(struct syscall_frame *f) {
    struct file *file = get_fd(f->rdi);
    if (!file)
        return -EBADF;
    return vfs_seek(file, (int64_t)f->rsi, (int)f->rdx);
}

static int64_t sys_pipe(struct syscall_frame *f) {
    if (!user_check(f->rdi, 2 * sizeof(int), 1))
        return -EFAULT;
    struct process *p = cur();
    int rfd = free_fd(p), wfd = rfd + 1;
    if (rfd < 0)
        return rfd;
    while (wfd < MAX_FDS && p->fds[wfd])
        wfd++;
    if (wfd >= MAX_FDS)
        return -EMFILE;
    struct file *r, *w;
    int err = pipe_create(&r, &w);
    if (err)
        return err;
    p->fds[rfd] = r;
    p->fds[wfd] = w;
    int fds[2] = { rfd, wfd };
    if (copy_to_user(f->rdi, fds, sizeof fds)) {
        vfs_close(r);
        vfs_close(w);
        p->fds[rfd] = p->fds[wfd] = 0;
        return -EFAULT;
    }
    return 0;
}

static int64_t sys_mmap(struct syscall_frame *f) {
    return mm_map(cur(), f->rdi, f->rsi, (int)f->rdx, (int)f->r10);
}

static int64_t sys_munmap(struct syscall_frame *f) {
    return mm_unmap(cur(), f->rdi, f->rsi);
}

static int64_t sys_mprotect(struct syscall_frame *f) {
    return mm_protect(cur(), f->rdi, f->rsi, (int)f->rdx);
}

static int64_t sys_sigaction(struct syscall_frame *f) {
    return signal_action((int)f->rdi, f->rsi, f->rdx);
}

static int64_t sys_sigprocmask(struct syscall_frame *f) {
    return signal_mask((int)f->rdi, (uint32_t)f->rsi);
}

static int64_t sys_sigreturn(struct syscall_frame *f) {
    signal_return(f);
}

static int64_t sys_exit(struct syscall_frame *f) {
    process_exit((int)f->rdi);
}

static int64_t sys_exec(struct syscall_frame *f) {
    char path[PATH_MAX];
    char *args[MAX_ARGS];
    int argc = 0;
    int r = user_path(f->rdi, path);
    if (!r)
        r = copy_argv(f->rsi, args, &argc);
    if (!r)
        r = process_spawn(path, argc, (const char *const *)args);
    free_argv(args, argc);
    return r;
}

static int64_t sys_execve(struct syscall_frame *f) {
    char path[PATH_MAX];
    char *args[MAX_ARGS];
    int argc = 0;
    int r = user_path(f->rdi, path);
    if (!r)
        r = copy_argv(f->rsi, args, &argc);
    if (!r)
        r = process_execve(f, path, argc, (const char *const *)args);
    free_argv(args, argc);
    return r;
}

static int64_t sys_wait(struct syscall_frame *f) {
    int status = 0;
    if (f->rsi && !user_check(f->rsi, sizeof(int), 1))
        return -EFAULT;
    int r = process_wait((int)f->rdi, &status, (int)f->rdx);
    if (r > 0 && f->rsi)
        *(int *)f->rsi = status;
    return r;
}

static int64_t sys_fork(struct syscall_frame *f) {
    return process_fork(f);
}

static int64_t sys_readdir(struct syscall_frame *f) {
    char path[PATH_MAX];
    int r = user_path(f->rdi, path);
    if (r)
        return r;
    if (!user_check(f->rdx, sizeof(struct dirent), 1))
        return -EFAULT;
    return vfs_readdir(path, f->rsi, (struct dirent *)f->rdx);
}

static int64_t sys_stat(struct syscall_frame *f) {
    char path[PATH_MAX];
    int r = user_path(f->rdi, path);
    if (r)
        return r;
    if (!user_check(f->rsi, sizeof(struct dirent), 1))
        return -EFAULT;
    return vfs_stat(path, (struct dirent *)f->rsi);
}

static int64_t sys_mkdir(struct syscall_frame *f) {
    char path[PATH_MAX];
    int r = user_path(f->rdi, path);
    return r ? r : vfs_mkdir(path, cur()->uid);
}

static int64_t sys_unlink(struct syscall_frame *f) {
    char path[PATH_MAX];
    int r = user_path(f->rdi, path);
    return r ? r : vfs_unlink(path, cur()->uid);
}

static int64_t sys_chdir(struct syscall_frame *f) {
    char path[PATH_MAX];
    struct dirent st;
    int r = user_path(f->rdi, path);
    if (!r)
        r = vfs_stat(path, &st);
    if (!r && st.type != DT_DIR)
        r = -ENOTDIR;
    if (!r)
        strcpy(cur()->cwd, path);
    return r;
}

static int64_t sys_getcwd(struct syscall_frame *f) {
    const char *cwd = cur()->cwd;
    uint64_t n = strlen(cwd) + 1;
    if (n > f->rsi)
        return -EINVAL;
    int r = copy_to_user(f->rdi, cwd, n);
    return r ? r : (int64_t)(n - 1);
}

static int64_t sys_chmod(struct syscall_frame *f) {
    char path[PATH_MAX];
    int r = user_path(f->rdi, path);
    return r ? r : vfs_chmod(path, (uint32_t)f->rsi, cur()->uid);
}

static int64_t sys_mount(struct syscall_frame *f) {
    char source[32], target[PATH_MAX], type[16];
    int r = user_string(f->rdi, source, sizeof source);
    if (!r)
        r = user_path(f->rsi, target);
    if (!r)
        r = user_string(f->rdx, type, sizeof type);
    if (!r && cur()->uid != UID_ROOT && strcmp(type, "tmpfs") != 0 && strcmp(type, "fat32") != 0)
        r = -EPERM;
    return r ? r : vfs_mount(source, target, type);
}

static int64_t sys_umount(struct syscall_frame *f) {
    char target[PATH_MAX];
    int r = user_path(f->rdi, target);
    return r ? r : vfs_umount(target);
}

static int64_t sys_mounts(struct syscall_frame *f) {
    struct mount_info info;
    int r = vfs_mount_info((int)f->rdi, &info);
    if (r == 1 && copy_to_user(f->rsi, &info, sizeof info))
        return -EFAULT;
    return r;
}

static int64_t sys_sleep(struct syscall_frame *f) {
    uint64_t end = uptime_ms() + f->rdi;
    for (;;) {
        uint64_t now = uptime_ms();
        if (now >= end)
            return 0;
        if (thread_killed(thread_current()))
            return -EINTR;
        sleep(end - now);
    }
}

static int64_t sys_getpid(struct syscall_frame *f) {
    (void)f;
    return cur()->pid;
}

static int64_t sys_getppid(struct syscall_frame *f) {
    (void)f;
    return cur()->ppid;
}

static int64_t sys_getuid(struct syscall_frame *f) {
    (void)f;
    return cur()->ruid;
}

static int64_t sys_setuid(struct syscall_frame *f) {
    struct process *p = cur();
    uint32_t uid = (uint32_t)f->rdi;
    if (p->uid == UID_ROOT)
        p->uid = p->ruid = uid;
    else if (uid == p->ruid)
        p->uid = uid;
    else
        return -EPERM;
    return 0;
}

static int64_t sys_geteuid(struct syscall_frame *f) {
    (void)f;
    return cur()->uid;
}

static int64_t sys_chown(struct syscall_frame *f) {
    char path[PATH_MAX];
    int r = user_path(f->rdi, path);
    return r ? r : vfs_chown(path, (uint32_t)f->rsi, cur()->uid);
}

static int64_t sys_ttyecho(struct syscall_frame *f) {
    tty_set_echo((int)f->rdi);
    return 0;
}

static int64_t sys_sbrk(struct syscall_frame *f) {
    struct process *p = cur();
    int64_t inc = (int64_t)f->rdi;
    uint64_t old = p->brk;
    if (inc < 0 || inc > 256L * 1024 * 1024 || old + inc > MMAP_BASE)
        return -ENOMEM;
    if ((uint64_t)inc > pmm_free_pages() * PAGE_SIZE)
        return -ENOMEM;
    p->brk = old + inc;
    return old;
}

static int64_t sys_uptime(struct syscall_frame *f) {
    (void)f;
    return uptime_ms();
}

extern char _kernel_start[], _kernel_end[];

static int64_t sys_meminfo(struct syscall_frame *f) {
    struct mem_info m;
    memset(&m, 0, sizeof m);
    m.page_size = PAGE_SIZE;
    m.page_faults = page_faults_handled();
    m.cow_copies = page_fault_cow_copies();
    m.total_kb = pmm_total_pages() * PAGE_SIZE / 1024;
    m.free_kb = pmm_free_pages() * PAGE_SIZE / 1024;
    m.used_kb = m.total_kb - m.free_kb;
    m.heap_kb = heap_size() / 1024;
    struct proc_info *list = kmalloc(sizeof(struct proc_info) * MAX_PROCS);
    int n = list ? process_list(list, MAX_PROCS) : 0;
    for (int i = 0; i < n; i++)
        m.user_kb += list[i].mem_kb;
    kfree(list);
    m.kernel_kb = m.used_kb > m.user_kb ? m.used_kb - m.user_kb : 0;
    m.kernel_kb += (uint64_t)(_kernel_end - _kernel_start) / 1024;
    return copy_to_user(f->rdi, &m, sizeof m);
}

static int64_t sys_sysinfo(struct syscall_frame *f) {
    struct sys_info info;
    memset(&info, 0, sizeof info);
    strcpy(info.os_name, "x86_64-os");
    strcpy(info.version, KERNEL_VERSION);
    strcpy(info.boot_mode, boot_info()->uefi ? "UEFI via Limine" : "BIOS via Limine");
    cpu_brand(info.cpu, sizeof info.cpu);
    info.uptime_ms = uptime_ms();
    info.total_kb = pmm_total_pages() * PAGE_SIZE / 1024;
    info.free_kb = pmm_free_pages() * PAGE_SIZE / 1024;
    info.heap_kb = heap_used() / 1024;
    info.fs_kb = vfs_used_bytes() / 1024;
    info.processes = process_count();
    info.disk_total_kb = fat_mounted() ? fat_total_kb() : 0;
    info.disk_free_kb = fat_mounted() ? fat_free_kb() : 0;
    extern uint64_t boot_ms;
    info.boot_ms = boot_ms;
    info.syscalls = syscall_count();
    strncpy(info.boot_options, boot_info()->cmdline, sizeof info.boot_options - 1);
    info.cpus = (uint64_t)cpu_online_count();
    for (int i = 0; i < 16 && i < MAX_CPUS; i++) {
        struct cpu *c = cpu_get(i);
        info.cpu_busy_ms[i] = c->busy_ticks * 1000 / PIT_HZ;
        info.cpu_idle_ms[i] = c->idle_ticks * 1000 / PIT_HZ;
    }
    return copy_to_user(f->rdi, &info, sizeof info);
}

static int64_t sys_ps(struct syscall_frame *f) {
    uint64_t max = f->rsi > MAX_PROCS ? MAX_PROCS : f->rsi;
    if (!user_check(f->rdi, max * sizeof(struct proc_info), 1))
        return -EFAULT;
    return process_list((struct proc_info *)f->rdi, (int)max);
}

static int64_t sys_kill(struct syscall_frame *f) {
    return signal_kill((int)f->rdi, (int)f->rsi, cur()->uid);
}

static int64_t sys_setpriority(struct syscall_frame *f) {
    return process_set_priority((int)f->rdi, (int)f->rsi, cur()->uid);
}

static int64_t sys_schedinfo(struct syscall_frame *f) {
    struct sched_stats s;
    sched_get_stats(&s);
    struct sched_info info;
    memset(&info, 0, sizeof info);
    info.policy = s.policy;
    strncpy(info.policy_name, sched_policy_name(s.policy), sizeof info.policy_name - 1);
    info.quantum_ms = s.quantum_ms;
    info.switches = s.switches;
    info.threads = s.threads;
    info.total_ticks = s.total_ticks;
    info.idle_ticks = s.idle_ticks;
    info.completed = s.completed;
    info.avg_wait_ms = s.avg_wait_ms;
    info.avg_turnaround_ms = s.avg_turnaround_ms;
    info.avg_response_ms = s.avg_response_ms;
    return copy_to_user(f->rdi, &info, sizeof info);
}

static int64_t sys_schedset(struct syscall_frame *f) {
    return sched_set_policy((int)f->rdi, f->rsi) ? -EINVAL : 0;
}

static int64_t sys_yield(struct syscall_frame *f) {
    (void)f;
    yield();
    return 0;
}

static int64_t sys_power(struct syscall_frame *f) {
    if (f->rdi == 0)
        power_reboot();
    if (f->rdi == 1)
        power_shutdown();
    return -EINVAL;
}

static int64_t sys_netinfo(struct syscall_frame *f) {
    struct net_info n;
    memset(&n, 0, sizeof n);
    memcpy(n.mac, net_cfg.mac, 6);
    n.up = (uint8_t)net_cfg.up;
    n.dhcp = (uint8_t)net_cfg.dhcp;
    n.ip = net_cfg.ip;
    n.netmask = net_cfg.netmask;
    n.gateway = net_cfg.gateway;
    n.dns = net_cfg.dns;
    n.rx_packets = net_cfg.rx_packets;
    n.tx_packets = net_cfg.tx_packets;
    n.rx_bytes = net_cfg.rx_bytes;
    n.tx_bytes = net_cfg.tx_bytes;
    n.dropped = net_cfg.dropped;
    return copy_to_user(f->rdi, &n, sizeof n);
}

static int64_t sys_ping(struct syscall_frame *f) {
    int timeout = f->rdx > 10000 ? 10000 : (int)f->rdx;
    return icmp_ping((uint32_t)f->rdi, (uint16_t)f->rsi, timeout, 0);
}

static int64_t sys_resolve(struct syscall_frame *f) {
    char name[128];
    int r = user_string(f->rdi, name, sizeof name);
    if (r)
        return r;
    uint32_t ip;
    r = dns_resolve(name, &ip);
    if (r)
        return r;
    return copy_to_user(f->rsi, &ip, sizeof ip);
}

static int install(struct file *file) {
    int fd = free_fd(cur());
    if (fd < 0)
        vfs_close(file);
    else
        cur()->fds[fd] = file;
    return fd;
}

static struct file *get_socket(int64_t fd, int *err) {
    struct file *file = get_fd(fd);
    *err = !file ? -EBADF : !socket_check(file) ? -ENOTSOCK : 0;
    return *err ? 0 : file;
}

static int64_t sys_socket(struct syscall_frame *f) {
    struct file *file;
    int r = socket_open((int)f->rdi, &file);
    return r ? r : install(file);
}

static int64_t sys_connect(struct syscall_frame *f) {
    int err;
    struct file *s = get_socket(f->rdi, &err);
    return s ? socket_connect(s, (uint32_t)f->rsi, (uint16_t)f->rdx) : err;
}

static int64_t sys_send(struct syscall_frame *f) {
    int err;
    struct file *s = get_socket(f->rdi, &err);
    if (!s)
        return err;
    if (!user_check(f->rsi, f->rdx, 0))
        return -EFAULT;
    int64_t r = socket_send(s, (const void *)f->rsi, f->rdx);
    if (r == -EPIPE)
        signal_send(cur(), SIGPIPE);
    return r;
}

static int64_t sys_recv(struct syscall_frame *f) {
    int err;
    struct file *s = get_socket(f->rdi, &err);
    if (!s)
        return err;
    if (!user_check(f->rsi, f->rdx, 1))
        return -EFAULT;
    int timeout = (int64_t)f->r10 < 0 ? -1 : f->r10 > 600000 ? 600000 : (int)f->r10;
    return socket_recv(s, (void *)f->rsi, f->rdx, timeout);
}

static int64_t sys_sockclose(struct syscall_frame *f) {
    int err;
    if (!get_socket(f->rdi, &err))
        return err;
    vfs_close(cur()->fds[f->rdi]);
    cur()->fds[f->rdi] = 0;
    return 0;
}

static int64_t sys_poll(struct syscall_frame *f) {
    uint64_t n = f->rsi;
    if (n > MAX_FDS)
        return -EINVAL;
    struct pollfd fds[MAX_FDS];
    if (n && copy_from_user(fds, f->rdi, n * sizeof fds[0]))
        return -EFAULT;
    int64_t timeout = (int64_t)f->rdx;
    uint64_t start = uptime_ms();
    for (;;) {
        int ready = 0;
        for (uint64_t i = 0; i < n; i++) {
            struct file *file = get_fd(fds[i].fd);
            if (fds[i].fd < 0) {
                fds[i].revents = 0;
                continue;
            }
            int m = file ? vfs_poll(file) : POLLNVAL;
            fds[i].revents = (short)(m & (fds[i].events | POLLERR | POLLHUP | POLLNVAL));
            if (fds[i].revents)
                ready++;
        }
        if (ready || timeout == 0 || (timeout > 0 && uptime_ms() - start >= (uint64_t)timeout)) {
            if (n && copy_to_user(f->rdi, fds, n * sizeof fds[0]))
                return -EFAULT;
            return ready;
        }
        if (thread_killed(thread_current()))
            return -EINTR;
        sleep(2);
    }
}

static int64_t sys_arptable(struct syscall_frame *f) {
    struct arp_info a;
    memset(&a, 0, sizeof a);
    int r = arp_entry((int)f->rdi, &a.ip, a.mac);
    if (r == 1 && copy_to_user(f->rsi, &a, sizeof a))
        return -EFAULT;
    return r;
}

static int64_t sys_win_create(struct syscall_frame *f) {
    char title[32];
    int r = user_string(f->rdi, title, sizeof title);
    if (r == -EINVAL) {
        title[sizeof title - 1] = 0;
        r = 0;
    }
    return r ? r : wm_user_create(cur()->pid, title, (int)f->rsi, (int)f->rdx);
}

static int64_t sys_win_update(struct syscall_frame *f) {
    int w = (int)f->rdx, h = (int)f->r10;
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096)
        return -EINVAL;
    if (!user_check(f->rsi, (uint64_t)w * h * 4, 0))
        return -EFAULT;
    return wm_user_update(cur()->pid, (int)f->rdi, (const uint32_t *)f->rsi, w, h);
}

static int64_t sys_win_event(struct syscall_frame *f) {
    struct gui_event ev;
    int timeout = f->rdx > 60000 ? 60000 : (int)f->rdx;
    int r = wm_user_event(cur()->pid, (int)f->rdi, &ev, timeout);
    if (r == 1 && copy_to_user(f->rsi, &ev, sizeof ev))
        return -EFAULT;
    return r;
}

static int64_t sys_notify(struct syscall_frame *f) {
    char text[60];
    int r = user_string(f->rdi, text, sizeof text);
    if (r == -EINVAL) {
        text[sizeof text - 1] = 0;
        r = 0;
    }
    if (!r)
        notify("%s", text);
    return r;
}

static int64_t sys_mutex_create(struct syscall_frame *f) { (void)f; return umutex_create(); }
static int64_t sys_mutex_lock(struct syscall_frame *f) { return umutex_lock((int)f->rdi); }
static int64_t sys_mutex_unlock(struct syscall_frame *f) { return umutex_unlock((int)f->rdi); }
static int64_t sys_mutex_destroy(struct syscall_frame *f) { return umutex_destroy((int)f->rdi); }

static int64_t sys_futex(struct syscall_frame *f) {
    if (f->rsi == FUTEX_WAIT)
        return futex_wait(f->rdi, (uint32_t)f->rdx, f->r10);
    if (f->rsi == FUTEX_WAKE)
        return futex_wake(f->rdi, f->rdx);
    return -EINVAL;
}

static int64_t sys_thread_create(struct syscall_frame *f) {
    return process_thread_create(f->rdi, f->rsi, f->rdx, f->r10);
}

static int64_t sys_thread_exit(struct syscall_frame *f) {
    process_thread_exit((int)f->rdi);
}

static int64_t sys_thread_join(struct syscall_frame *f) {
    return process_thread_join((int)f->rdi);
}

static int64_t sys_gettid(struct syscall_frame *f) {
    (void)f;
    return thread_current()->tid;
}

static int64_t sys_usbinfo(struct syscall_frame *f) {
    const struct usb_device *d = usb_get((int)f->rdi);
    if (!d)
        return 0;
    struct usb_info u;
    memset(&u, 0, sizeof u);
    u.vendor = d->vendor;
    u.product = d->product;
    u.cls = d->cls;
    u.subclass = d->subclass;
    u.protocol = d->protocol;
    u.port = (uint8_t)d->port;
    u.addr = (uint8_t)d->addr;
    u.low_speed = (uint8_t)d->low_speed;
    strncpy(u.name, d->product_name, sizeof u.name - 1);
    strncpy(u.maker, d->manufacturer, sizeof u.maker - 1);
    return copy_to_user(f->rsi, &u, sizeof u) ? -EFAULT : 1;
}

static int tty_fd(int64_t fd) {
    struct file *file = get_fd(fd);
    if (!file)
        return -EBADF;
    return file->ops == dev_console_ops() ? 0 : -ENOTTY;
}

static int64_t sys_tcsetpgrp(struct syscall_frame *f) {
    int r = tty_fd(f->rdi);
    return r ? r : tty_setpgrp((int)f->rsi);
}

static int64_t sys_tcgetpgrp(struct syscall_frame *f) {
    int r = tty_fd(f->rdi);
    return r ? r : tty_getpgrp();
}

static int64_t sys_setpgid(struct syscall_frame *f) {
    return process_setpgid((int)f->rdi, (int)f->rsi);
}

static int64_t sys_getpgid(struct syscall_frame *f) {
    return process_getpgid((int)f->rdi);
}

static int64_t sys_setsid(struct syscall_frame *f) {
    (void)f;
    return process_setsid();
}

static int64_t sys_getsid(struct syscall_frame *f) {
    return process_getsid((int)f->rdi);
}

static int64_t sys_listen(struct syscall_frame *f) {
    int err;
    struct file *s = get_socket(f->rdi, &err);
    return s ? socket_listen(s, (uint16_t)f->rsi) : err;
}

static int64_t sys_accept(struct syscall_frame *f) {
    int err;
    struct file *s = get_socket(f->rdi, &err);
    if (!s)
        return err;
    uint32_t ip = 0;
    if (f->rdx && !user_check(f->rdx, sizeof ip, 1))
        return -EFAULT;
    int timeout = (int64_t)f->rsi < 0 ? -1 : f->rsi > 600000 ? 600000 : (int)f->rsi;
    if (free_fd(cur()) < 0)
        return -EMFILE;
    struct file *conn;
    int r = socket_accept(s, timeout, &ip, &conn);
    if (r)
        return r;
    if (f->rdx)
        *(uint32_t *)f->rdx = ip;
    return install(conn);
}

const syscall_fn syscall_table[SYS_COUNT] = {
    [SYS_LISTEN] = sys_listen, [SYS_ACCEPT] = sys_accept,
    [SYS_DUP] = sys_dup, [SYS_DUP2] = sys_dup2, [SYS_LSEEK] = sys_lseek, [SYS_PIPE] = sys_pipe,
    [SYS_SIGACTION] = sys_sigaction, [SYS_SIGPROCMASK] = sys_sigprocmask, [SYS_SIGRETURN] = sys_sigreturn, [SYS_POLL] = sys_poll,
    [SYS_MMAP] = sys_mmap, [SYS_MUNMAP] = sys_munmap, [SYS_MPROTECT] = sys_mprotect,
    [SYS_TCSETPGRP] = sys_tcsetpgrp, [SYS_TCGETPGRP] = sys_tcgetpgrp, [SYS_SETPGID] = sys_setpgid,
    [SYS_GETEUID] = sys_geteuid, [SYS_CHOWN] = sys_chown, [SYS_TTYECHO] = sys_ttyecho, [SYS_FUTEX] = sys_futex,
    [SYS_GETPGID] = sys_getpgid, [SYS_SETSID] = sys_setsid, [SYS_GETSID] = sys_getsid,
    [SYS_USBINFO] = sys_usbinfo,
    [SYS_MUTEX_CREATE] = sys_mutex_create, [SYS_MUTEX_LOCK] = sys_mutex_lock,
    [SYS_MUTEX_UNLOCK] = sys_mutex_unlock, [SYS_MUTEX_DESTROY] = sys_mutex_destroy,
    [SYS_THREAD_CREATE] = sys_thread_create, [SYS_THREAD_EXIT] = sys_thread_exit,
    [SYS_THREAD_JOIN] = sys_thread_join, [SYS_GETTID] = sys_gettid,
    [SYS_WIN_CREATE] = sys_win_create, [SYS_WIN_UPDATE] = sys_win_update,
    [SYS_WIN_EVENT] = sys_win_event, [SYS_NOTIFY] = sys_notify,
    [SYS_NETINFO] = sys_netinfo, [SYS_PING] = sys_ping, [SYS_RESOLVE] = sys_resolve,
    [SYS_SOCKET] = sys_socket, [SYS_CONNECT] = sys_connect, [SYS_SEND] = sys_send,
    [SYS_RECV] = sys_recv, [SYS_SOCKCLOSE] = sys_sockclose, [SYS_ARPTABLE] = sys_arptable,
    [SYS_READ] = sys_read, [SYS_WRITE] = sys_write, [SYS_OPEN] = sys_open,
    [SYS_CLOSE] = sys_close, [SYS_EXIT] = sys_exit, [SYS_EXEC] = sys_exec,
    [SYS_WAIT] = sys_wait, [SYS_FORK] = sys_fork, [SYS_READDIR] = sys_readdir,
    [SYS_STAT] = sys_stat, [SYS_MKDIR] = sys_mkdir, [SYS_UNLINK] = sys_unlink,
    [SYS_CHDIR] = sys_chdir, [SYS_GETCWD] = sys_getcwd, [SYS_CHMOD] = sys_chmod,
    [SYS_MOUNT] = sys_mount, [SYS_UMOUNT] = sys_umount, [SYS_MOUNTS] = sys_mounts,
    [SYS_SLEEP] = sys_sleep, [SYS_GETPID] = sys_getpid, [SYS_GETPPID] = sys_getppid,
    [SYS_GETUID] = sys_getuid, [SYS_SETUID] = sys_setuid, [SYS_EXECVE] = sys_execve,
    [SYS_SBRK] = sys_sbrk, [SYS_UPTIME] = sys_uptime, [SYS_MEMINFO] = sys_meminfo,
    [SYS_SYSINFO] = sys_sysinfo, [SYS_PS] = sys_ps, [SYS_KILL] = sys_kill,
    [SYS_SETPRIORITY] = sys_setpriority, [SYS_SCHEDINFO] = sys_schedinfo,
    [SYS_SCHEDSET] = sys_schedset, [SYS_YIELD] = sys_yield, [SYS_POWER] = sys_power,
};
