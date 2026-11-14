#include "libc.h"

int errno;

int64_t syscall6(uint64_t n, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e) {
    int64_t r;
    register uint64_t r10 asm("r10") = d;
    register uint64_t r8 asm("r8") = e;
    asm volatile ("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8)
                  : "rcx", "r11", "memory");
    return r;
}

static int64_t sys(uint64_t n, uint64_t a, uint64_t b, uint64_t c) {
    int64_t r = syscall6(n, a, b, c, 0, 0);
    if (r < 0 && r > -4096) {
        errno = (int)-r;
        return -1;
    }
    return r;
}

int64_t read(int fd, void *buf, uint64_t n) { return sys(SYS_READ, fd, (uint64_t)buf, n); }
int64_t write(int fd, const void *buf, uint64_t n) { return sys(SYS_WRITE, fd, (uint64_t)buf, n); }
int open(const char *path, int flags) { return sys(SYS_OPEN, (uint64_t)path, flags, 0); }
int close(int fd) { return sys(SYS_CLOSE, fd, 0, 0); }
int dup(int fd) { return sys(SYS_DUP, fd, 0, 0); }
int dup2(int fd, int to) { return sys(SYS_DUP2, fd, to, 0); }
int64_t lseek(int fd, int64_t offset, int whence) { return sys(SYS_LSEEK, fd, offset, whence); }
int pipe(int fds[2]) { return sys(SYS_PIPE, (uint64_t)fds, 0, 0); }
void *mmap(void *addr, uint64_t len, int prot, int flags, int fd, int64_t offset) {
    (void)fd;
    (void)offset;
    int64_t r = syscall6(SYS_MMAP, (uint64_t)addr, len, prot, flags, 0);
    if (r < 0 && r > -4096) {
        errno = (int)-r;
        return MAP_FAILED;
    }
    return (void *)r;
}
int munmap(void *addr, uint64_t len) { return sys(SYS_MUNMAP, (uint64_t)addr, len, 0); }
int mprotect(void *addr, uint64_t len, int prot) { return sys(SYS_MPROTECT, (uint64_t)addr, len, prot); }
int exec(const char *path, char *const argv[]) { return sys(SYS_EXEC, (uint64_t)path, (uint64_t)argv, 0); }
int execve(const char *path, char *const argv[]) { return sys(SYS_EXECVE, (uint64_t)path, (uint64_t)argv, 0); }
int fork(void) { return sys(SYS_FORK, 0, 0, 0); }
int waitpid(int pid, int *status, int options) { return sys(SYS_WAIT, pid, (uint64_t)status, options); }
int readdir(const char *path, uint64_t i, struct dirent *o) { return sys(SYS_READDIR, (uint64_t)path, i, (uint64_t)o); }
int stat(const char *path, struct dirent *out) { return sys(SYS_STAT, (uint64_t)path, (uint64_t)out, 0); }
int mkdir(const char *path) { return sys(SYS_MKDIR, (uint64_t)path, 0, 0); }
int unlink(const char *path) { return sys(SYS_UNLINK, (uint64_t)path, 0, 0); }
int chdir(const char *path) { return sys(SYS_CHDIR, (uint64_t)path, 0, 0); }
int getcwd(char *buf, uint64_t size) { return sys(SYS_GETCWD, (uint64_t)buf, size, 0); }
int chmod(const char *path, uint32_t mode) { return sys(SYS_CHMOD, (uint64_t)path, mode, 0); }
int mount(const char *s, const char *t, const char *type) { return sys(SYS_MOUNT, (uint64_t)s, (uint64_t)t, (uint64_t)type); }
int umount(const char *target) { return sys(SYS_UMOUNT, (uint64_t)target, 0, 0); }
int mounts(int index, struct mount_info *out) { return sys(SYS_MOUNTS, index, (uint64_t)out, 0); }
int sleep_ms(uint64_t ms) { return sys(SYS_SLEEP, ms, 0, 0); }
int getpid(void) { return sys(SYS_GETPID, 0, 0, 0); }
int getppid(void) { return sys(SYS_GETPPID, 0, 0, 0); }
int getuid(void) { return sys(SYS_GETUID, 0, 0, 0); }
int setuid(int uid) { return sys(SYS_SETUID, uid, 0, 0); }
void *sbrk(int64_t inc) { return (void *)sys(SYS_SBRK, inc, 0, 0); }
uint64_t uptime_ms(void) { return sys(SYS_UPTIME, 0, 0, 0); }
int meminfo(struct mem_info *out) { return sys(SYS_MEMINFO, (uint64_t)out, 0, 0); }
int sysinfo(struct sys_info *out) { return sys(SYS_SYSINFO, (uint64_t)out, 0, 0); }
int ps(struct proc_info *out, int max) { return sys(SYS_PS, (uint64_t)out, max, 0); }
int kill(int pid, int sig) { return sys(SYS_KILL, pid, sig, 0); }
int raise(int sig) { return kill(getpid(), sig); }
extern void __restore_rt(void);
sighandler_t signal(int sig, sighandler_t handler) {
    int64_t r = sys(SYS_SIGACTION, sig, (uint64_t)handler, (uint64_t)__restore_rt);
    return r < 0 ? SIG_ERR : (sighandler_t)r;
}
int sigprocmask(int how, const sigset_t *set, sigset_t *old) {
    int64_t r = set ? sys(SYS_SIGPROCMASK, how, *set, 0) : sys(SYS_SIGPROCMASK, SIG_BLOCK, 0, 0);
    if (r < 0)
        return -1;
    if (old)
        *old = (sigset_t)r;
    return 0;
}
int setpriority(int pid, int priority) { return sys(SYS_SETPRIORITY, pid, priority, 0); }
int schedinfo(struct sched_info *out) { return sys(SYS_SCHEDINFO, (uint64_t)out, 0, 0); }
int schedset(int policy, uint64_t quantum_ms) { return sys(SYS_SCHEDSET, policy, quantum_ms, 0); }
int yield(void) { return sys(SYS_YIELD, 0, 0, 0); }
int power(int what) { return sys(SYS_POWER, what, 0, 0); }

int netinfo(struct net_info *out) { return sys(SYS_NETINFO, (uint64_t)out, 0, 0); }
int ping(uint32_t ip, int seq, int timeout_ms) { return sys(SYS_PING, ip, seq, timeout_ms); }
int resolve(const char *name, uint32_t *ip) { return sys(SYS_RESOLVE, (uint64_t)name, (uint64_t)ip, 0); }
int socket(int type) { return sys(SYS_SOCKET, type, 0, 0); }
int connect(int s, uint32_t ip, int port) { return sys(SYS_CONNECT, s, ip, port); }
int64_t send(int s, const void *buf, uint64_t len) { return sys(SYS_SEND, s, (uint64_t)buf, len); }
int sockclose(int s) { return sys(SYS_SOCKCLOSE, s, 0, 0); }
int poll(struct pollfd *fds, int n, int timeout_ms) { return sys(SYS_POLL, (uint64_t)fds, n, (uint64_t)(int64_t)timeout_ms); }
int arptable(int index, struct arp_info *out) { return sys(SYS_ARPTABLE, index, (uint64_t)out, 0); }

int64_t recv(int s, void *buf, uint64_t len, int timeout_ms) {
    int64_t r = syscall6(SYS_RECV, s, (uint64_t)buf, len, timeout_ms, 0);
    if (r < 0) {
        errno = (int)-r;
        return -1;
    }
    return r;
}

int mutex_create(void) { return sys(SYS_MUTEX_CREATE, 0, 0, 0); }
int mutex_lock(int m) { return sys(SYS_MUTEX_LOCK, m, 0, 0); }
int mutex_unlock(int m) { return sys(SYS_MUTEX_UNLOCK, m, 0, 0); }
int mutex_destroy(int m) { return sys(SYS_MUTEX_DESTROY, m, 0, 0); }
int usbinfo(int index, struct usb_info *out) { return sys(SYS_USBINFO, index, (uint64_t)out, 0); }
int setpgid(int pid, int pgid) { return sys(SYS_SETPGID, pid, pgid, 0); }
int getpgid(int pid) { return sys(SYS_GETPGID, pid, 0, 0); }
int getpgrp(void) { return getpgid(0); }
int setsid(void) { return sys(SYS_SETSID, 0, 0, 0); }
int geteuid(void) { return sys(SYS_GETEUID, 0, 0, 0); }
int chown(const char *path, int uid) { return sys(SYS_CHOWN, (uint64_t)path, uid, 0); }
int ttyecho(int on) { return sys(SYS_TTYECHO, on, 0, 0); }
int getsid(int pid) { return sys(SYS_GETSID, pid, 0, 0); }
int tcsetpgrp(int fd, int pgid) { return sys(SYS_TCSETPGRP, fd, pgid, 0); }
int tcgetpgrp(int fd) { return sys(SYS_TCGETPGRP, fd, 0, 0); }
int listen(int s, int port) { return sys(SYS_LISTEN, s, port, 0); }
int accept(int s, int timeout_ms, uint32_t *ip) { return sys(SYS_ACCEPT, s, timeout_ms, (uint64_t)ip); }
int gettid(void) { return sys(SYS_GETTID, 0, 0, 0); }

int futex_wait(volatile int *addr, int val, int timeout_ms) {
    int64_t r = syscall6(SYS_FUTEX, (uint64_t)addr, FUTEX_WAIT, (uint32_t)val, (uint64_t)timeout_ms, 0);
    if (r < 0) {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

int futex_wake(volatile int *addr, int count) {
    return sys(SYS_FUTEX, (uint64_t)addr, FUTEX_WAKE, (uint64_t)count);
}

void lock_acquire(lock_t *l) {
    int c = __sync_val_compare_and_swap(l, 0, 1);
    if (c == 0)
        return;
    if (c != 2)
        c = __atomic_exchange_n(l, 2, __ATOMIC_ACQUIRE);
    while (c != 0) {
        futex_wait(l, 2, 0);
        c = __atomic_exchange_n(l, 2, __ATOMIC_ACQUIRE);
    }
}

void lock_release(lock_t *l) {
    if (__atomic_fetch_sub(l, 1, __ATOMIC_RELEASE) != 1) {
        __atomic_store_n(l, 0, __ATOMIC_RELEASE);
        futex_wake(l, 1);
    }
}

void thread_exit(int code) {
    sys(SYS_THREAD_EXIT, code, 0, 0);
    for (;;)
        ;
}

#define THREAD_STACK (64 * 1024)
#define MAX_THREADS 8

static struct {
    int tid;
    void *stack;
} stacks[MAX_THREADS];

static void thread_entry(int (*fn)(void *), void *arg) {
    thread_exit(fn(arg));
}

int thread_create(int (*fn)(void *), void *arg) {
    int slot = -1;
    for (int i = 0; i < MAX_THREADS; i++)
        if (!stacks[i].stack)
            slot = slot < 0 ? i : slot;
    if (slot < 0) {
        errno = ENOMEM;
        return -1;
    }
    char *stack = malloc(THREAD_STACK);
    if (!stack) {
        errno = ENOMEM;
        return -1;
    }
    int64_t r = syscall6(SYS_THREAD_CREATE, (uint64_t)thread_entry, (uint64_t)(stack + THREAD_STACK),
                         (uint64_t)fn, (uint64_t)arg, 0);
    if (r < 0) {
        free(stack);
        errno = (int)-r;
        return -1;
    }
    stacks[slot].tid = (int)r;
    stacks[slot].stack = stack;
    return (int)r;
}

int thread_join(int tid) {
    int64_t r = syscall6(SYS_THREAD_JOIN, tid, 0, 0, 0, 0);
    for (int i = 0; i < MAX_THREADS; i++) {
        if (stacks[i].stack && stacks[i].tid == tid) {
            free(stacks[i].stack);
            stacks[i].stack = 0;
        }
    }
    if (r < 0 && r > -4096) {
        errno = (int)-r;
        return -1;
    }
    return (int)r;
}

uint64_t free_kb(void) {
    struct mem_info m;
    return meminfo(&m) == 0 ? m.free_kb : 0;
}

int wait(int pid) {
    int status = 0;
    if (waitpid(pid, &status, 0) < 0)
        return -1;
    return status;
}

void exit(int code) {
    sys(SYS_EXIT, code, 0, 0);
    for (;;)
        ;
}
