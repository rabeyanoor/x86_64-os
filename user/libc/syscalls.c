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
int kill(int pid) { return sys(SYS_KILL, pid, 0, 0); }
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
int arptable(int index, struct arp_info *out) { return sys(SYS_ARPTABLE, index, (uint64_t)out, 0); }

int64_t recv(int s, void *buf, uint64_t len, int timeout_ms) {
    int64_t r = syscall6(SYS_RECV, s, (uint64_t)buf, len, timeout_ms, 0);
    if (r < 0) {
        errno = (int)-r;
        return -1;
    }
    return r;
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
