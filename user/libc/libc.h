#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

#include <minios.h>

extern int errno;

int64_t read(int fd, void *buf, uint64_t n);
int64_t write(int fd, const void *buf, uint64_t n);
int open(const char *path, int flags);
int close(int fd);
int dup(int fd);
int dup2(int fd, int to);
int64_t lseek(int fd, int64_t offset, int whence);
int pipe(int fds[2]);

#define MAP_FAILED ((void *)-1)
void *mmap(void *addr, uint64_t len, int prot, int flags, int fd, int64_t offset);
int munmap(void *addr, uint64_t len);
int mprotect(void *addr, uint64_t len, int prot);
__attribute__((noreturn)) void exit(int code);
int exec(const char *path, char *const argv[]);
int execve(const char *path, char *const argv[]);
int fork(void);
int waitpid(int pid, int *status, int options);
int wait(int pid);
int readdir(const char *path, uint64_t index, struct dirent *out);
int stat(const char *path, struct dirent *out);
int mkdir(const char *path);
int unlink(const char *path);
int chdir(const char *path);
int getcwd(char *buf, uint64_t size);
int chmod(const char *path, uint32_t mode);
int mount(const char *source, const char *target, const char *type);
int umount(const char *target);
int mounts(int index, struct mount_info *out);
int sleep_ms(uint64_t ms);
int getpid(void);
int getppid(void);
int getuid(void);
int geteuid(void);
int chown(const char *path, int uid);
int ttyecho(int on);
int setuid(int uid);
void *sbrk(int64_t inc);
uint64_t uptime_ms(void);
int meminfo(struct mem_info *out);
uint64_t free_kb(void);
int sysinfo(struct sys_info *out);
int ps(struct proc_info *out, int max);
int kill(int pid, int sig);
int raise(int sig);
typedef void (*sighandler_t)(int);
typedef uint32_t sigset_t;
#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)
#define SIG_ERR ((sighandler_t)-1)
#define sigmask(sig) (1u << (sig))
sighandler_t signal(int sig, sighandler_t handler);
int sigprocmask(int how, const sigset_t *set, sigset_t *old);
int setpriority(int pid, int priority);
int schedinfo(struct sched_info *out);
int schedset(int policy, uint64_t quantum_ms);
int yield(void);
int power(int what);
int netinfo(struct net_info *out);
int ping(uint32_t ip, int seq, int timeout_ms);
int resolve(const char *name, uint32_t *ip);
int socket(int type);
int connect(int s, uint32_t ip, int port);
int64_t send(int s, const void *buf, uint64_t len);
int64_t recv(int s, void *buf, uint64_t len, int timeout_ms);
int sockclose(int s);
int poll(struct pollfd *fds, int n, int timeout_ms);
int arptable(int index, struct arp_info *out);
void format_ip(uint32_t ip, char *out);
int mutex_create(void);
int mutex_lock(int m);
int mutex_unlock(int m);
int mutex_destroy(int m);
int futex_wait(volatile int *addr, int val, int timeout_ms);
int futex_wake(volatile int *addr, int count);
typedef volatile int lock_t;
void lock_acquire(lock_t *l);
void lock_release(lock_t *l);
int thread_create(int (*fn)(void *), void *arg);
__attribute__((noreturn)) void thread_exit(int code);
int thread_join(int tid);
int gettid(void);
int usbinfo(int index, struct usb_info *out);
int setpgid(int pid, int pgid);
int getpgid(int pid);
int getpgrp(void);
int setsid(void);
int getsid(int pid);
int tcsetpgrp(int fd, int pgid);
int tcgetpgrp(int fd);
int listen(int s, int port);
int accept(int s, int timeout_ms, uint32_t *ip);
int64_t http_get(const char *url, int out_fd, char *status, int status_size, int verbose);
char *strstr(const char *h, const char *n);
int64_t syscall6(uint64_t n, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e);

const char *strerror(int err);
void perror(const char *what);
const char *state_name(int state);
const char *user_name(int uid);

#define NAME_MAX_LEN 32
#define PASSWORD_MAX 128
#define HASH_MAX 96
enum { PW_EMPTY, PW_LOCKED, PW_SET };

struct passwd {
    char name[NAME_MAX_LEN];
    int uid, gid;
    char gecos[64];
    char home[64];
    char shell[64];
};

void sha256(const void *data, uint64_t len, uint8_t out[32]);
void hash_password(const char *pass, char *out);
int getpwnam(const char *name, struct passwd *out);
int getpwuid(int uid, struct passwd *out);
int next_free_uid(void);
int password_state(const char *name);
int check_password(const char *name, const char *pass);
int set_password_hash(const char *name, const char *hash);
int add_user_entry(const struct passwd *pw);
int in_group(const char *user, const char *group);
int add_to_group(const char *user, const char *group);
int valid_user_name(const char *name);
int read_password(const char *prompt, char *buf, int size);
int start_session(const struct passwd *pw);
void format_time(uint32_t t, char *out, int size);

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strcpy(char *d, const char *s);
char *strcat(char *d, const char *s);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
int atoi(const char *s);
char *strchr(const char *s, int c);
char *strncpy(char *d, const char *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
int64_t strtol(const char *s, char **end, int base);

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int snprintf(char *buf, size_t size, const char *fmt, ...);
int printf(const char *fmt, ...);
int puts(const char *s);
int64_t getline(char *buf, uint64_t size);

struct reader {
    int fd;
    int pos, len;
    char buf[512];
};

void reader_init(struct reader *r, int fd);
int64_t read_line(struct reader *r, char *line, uint64_t size);
int open_input(const char *name, const char *prog);

void *malloc(size_t n);
void free(void *p);
