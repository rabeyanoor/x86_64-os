#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

#define DT_FILE 1
#define DT_DIR  2

#define O_READ   0
#define O_CREATE 1
#define O_TRUNC  2
#define O_APPEND 4

struct sys_info {
    char version[16];
    uint64_t uptime_ms;
    uint64_t total_kb, free_kb, heap_kb, fs_kb;
    uint64_t switches, threads, processes, quantum_ms;
    uint64_t disk_total_kb, disk_free_kb;
};

struct proc_info {
    int pid, ppid;
    char name[32];
    int state;
    int priority;
    uint64_t cpu_ms;
};

struct dirent {
    char name[64];
    uint64_t size;
    uint32_t type;
};

int64_t read(int fd, void *buf, uint64_t n);
int64_t write(int fd, const void *buf, uint64_t n);
int open(const char *path, int flags);
int close(int fd);
__attribute__((noreturn)) void exit(int code);
int exec(const char *path, char *const argv[]);
int wait(int pid);
int readdir(const char *path, uint64_t index, struct dirent *out);
int sleep_ms(uint64_t ms);
int getpid(void);
void *sbrk(int64_t inc);
uint64_t uptime_ms(void);
uint64_t free_kb(void);
int mkdir(const char *path);
int unlink(const char *path);
int chdir(const char *path);
int getcwd(char *buf, uint64_t size);
int stat(const char *path, struct dirent *out);
int ps(struct proc_info *out, int max);
int kill(int pid);
int power(int what);
int sysinfo(struct sys_info *out);
int fork(void);

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strcpy(char *d, const char *s);
char *strcat(char *d, const char *s);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
int atoi(const char *s);

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int snprintf(char *buf, size_t size, const char *fmt, ...);
int printf(const char *fmt, ...);
int puts(const char *s);
int64_t getline(char *buf, uint64_t size);

void *malloc(size_t n);
void free(void *p);
