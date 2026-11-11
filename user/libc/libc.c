#include "libc.h"

enum {
    SYS_READ, SYS_WRITE, SYS_OPEN, SYS_CLOSE, SYS_EXIT, SYS_EXEC, SYS_WAIT,
    SYS_READDIR, SYS_SLEEP, SYS_GETPID, SYS_SBRK, SYS_UPTIME, SYS_MEMINFO,
    SYS_MKDIR, SYS_UNLINK, SYS_CHDIR, SYS_GETCWD, SYS_STAT, SYS_PS, SYS_KILL,
    SYS_POWER, SYS_SYSINFO, SYS_FORK,
};

static int64_t sys(uint64_t n, uint64_t a, uint64_t b, uint64_t c) {
    int64_t r;
    asm volatile ("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return r;
}

int64_t read(int fd, void *buf, uint64_t n) { return sys(SYS_READ, fd, (uint64_t)buf, n); }
int64_t write(int fd, const void *buf, uint64_t n) { return sys(SYS_WRITE, fd, (uint64_t)buf, n); }
int open(const char *path, int flags) { return sys(SYS_OPEN, (uint64_t)path, flags, 0); }
int close(int fd) { return sys(SYS_CLOSE, fd, 0, 0); }
int exec(const char *path, char *const argv[]) { return sys(SYS_EXEC, (uint64_t)path, (uint64_t)argv, 0); }
int wait(int pid) { return sys(SYS_WAIT, pid, 0, 0); }
int readdir(const char *path, uint64_t i, struct dirent *o) { return sys(SYS_READDIR, (uint64_t)path, i, (uint64_t)o); }
int sleep_ms(uint64_t ms) { return sys(SYS_SLEEP, ms, 0, 0); }
int getpid(void) { return sys(SYS_GETPID, 0, 0, 0); }
void *sbrk(int64_t inc) { return (void *)sys(SYS_SBRK, inc, 0, 0); }
uint64_t uptime_ms(void) { return sys(SYS_UPTIME, 0, 0, 0); }
uint64_t free_kb(void) { return sys(SYS_MEMINFO, 0, 0, 0); }
int mkdir(const char *path) { return sys(SYS_MKDIR, (uint64_t)path, 0, 0); }
int unlink(const char *path) { return sys(SYS_UNLINK, (uint64_t)path, 0, 0); }
int chdir(const char *path) { return sys(SYS_CHDIR, (uint64_t)path, 0, 0); }
int getcwd(char *buf, uint64_t size) { return sys(SYS_GETCWD, (uint64_t)buf, size, 0); }
int stat(const char *path, struct dirent *out) { return sys(SYS_STAT, (uint64_t)path, (uint64_t)out, 0); }
int ps(struct proc_info *out, int max) { return sys(SYS_PS, (uint64_t)out, max, 0); }
int kill(int pid) { return sys(SYS_KILL, pid, 0, 0); }
int power(int what) { return sys(SYS_POWER, what, 0, 0); }
int sysinfo(struct sys_info *out) { return sys(SYS_SYSINFO, (uint64_t)out, 0, 0); }
int fork(void) { return sys(SYS_FORK, 0, 0, 0); }

void exit(int code) {
    sys(SYS_EXIT, code, 0, 0);
    for (;;)
        ;
}

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) {
        if (*a != *b)
            return (unsigned char)*a - (unsigned char)*b;
        if (!*a)
            return 0;
    }
    return 0;
}

char *strcpy(char *d, const char *s) {
    char *r = d;
    while ((*d++ = *s++))
        ;
    return r;
}

char *strcat(char *d, const char *s) {
    strcpy(d + strlen(d), s);
    return d;
}

void *memset(void *d, int c, size_t n) {
    void *r = d;
    asm volatile ("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}

void *memcpy(void *d, const void *s, size_t n) {
    void *r = d;
    asm volatile ("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}

int atoi(const char *s) {
    int sign = 1, v = 0;
    if (*s == '-') {
        sign = -1;
        s++;
    }
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (*s++ - '0');
    return v * sign;
}

struct out {
    char *buf;
    size_t size, len;
};

static void put(struct out *o, char c) {
    if (o->len + 1 < o->size)
        o->buf[o->len] = c;
    o->len++;
}

static void put_num(struct out *o, uint64_t v, int base, int neg, int width, char pad, int left) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = "0123456789abcdef"[v % base];
        v /= base;
    } while (v);
    if (neg)
        tmp[n++] = '-';
    int len = n;
    if (!left)
        for (int i = n; i < width; i++)
            put(o, pad);
    while (n)
        put(o, tmp[--n]);
    if (left)
        for (int i = len; i < width; i++)
            put(o, ' ');
}

static void put_double(struct out *o, double v, int prec, int width, int left) {
    char tmp[48];
    int n = 0;
    if (prec > 15)
        prec = 15;
    if (v < 0) {
        tmp[n++] = '-';
        v = -v;
    }
    double scale = 1;
    for (int i = 0; i < prec; i++)
        scale *= 10;
    v += 0.5 / scale;
    if (v >= 1e18) {
        tmp[n++] = 'i';
        tmp[n++] = 'n';
        tmp[n++] = 'f';
        prec = 0;
    } else {
        uint64_t whole = (uint64_t)v;
        double frac = v - (double)whole;
        char digits[24];
        int d = 0;
        do {
            digits[d++] = '0' + whole % 10;
            whole /= 10;
        } while (whole);
        while (d)
            tmp[n++] = digits[--d];
        if (prec) {
            tmp[n++] = '.';
            for (int i = 0; i < prec; i++) {
                frac *= 10;
                int digit = (int)frac;
                tmp[n++] = '0' + digit;
                frac -= digit;
            }
        }
    }
    if (!left)
        for (int i = n; i < width; i++)
            put(o, ' ');
    for (int i = 0; i < n; i++)
        put(o, tmp[i]);
    if (left)
        for (int i = n; i < width; i++)
            put(o, ' ');
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    struct out o = { buf, size, 0 };
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            put(&o, *fmt);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0, left = 0, lng = 0, prec = 6;
        if (*fmt == '-') { left = 1; fmt++; }
        if (*fmt == '0') { pad = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') {
            prec = 0;
            fmt++;
            while (*fmt >= '0' && *fmt <= '9')
                prec = prec * 10 + (*fmt++ - '0');
        }
        while (*fmt == 'l') { lng = 1; fmt++; }
        switch (*fmt) {
        case 'd': {
            int64_t v = lng ? va_arg(ap, int64_t) : va_arg(ap, int);
            put_num(&o, v < 0 ? -(uint64_t)v : (uint64_t)v, 10, v < 0, width, pad, left);
            break;
        }
        case 'u':
            put_num(&o, lng ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 10, 0, width, pad, left);
            break;
        case 'x':
            put_num(&o, lng ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 16, 0, width, pad, left);
            break;
        case 'f':
            put_double(&o, va_arg(ap, double), prec, width, left);
            break;
        case 'c':
            put(&o, (char)va_arg(ap, int));
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s)
                s = "(null)";
            int len = strlen(s);
            if (!left)
                for (int i = len; i < width; i++) put(&o, ' ');
            while (*s)
                put(&o, *s++);
            if (left)
                for (int i = len; i < width; i++) put(&o, ' ');
            break;
        }
        case '%':
            put(&o, '%');
            break;
        case 0:
            fmt--;
            break;
        }
    }
    if (size)
        buf[o.len < size ? o.len : size - 1] = 0;
    return o.len;
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int printf(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    write(1, buf, n < (int)sizeof buf ? n : (int)sizeof buf - 1);
    return n;
}

int puts(const char *s) {
    write(1, s, strlen(s));
    write(1, "\n", 1);
    return 0;
}

int64_t getline(char *buf, uint64_t size) {
    int64_t n = read(0, buf, size - 1);
    if (n < 0)
        return n;
    buf[n] = 0;
    if (n > 0 && buf[n - 1] == '\n')
        buf[--n] = 0;
    return n;
}

struct block {
    size_t size;
    struct block *next;
    int free;
    int pad;
};

static struct block *heap;

void *malloc(size_t n) {
    n = (n + 15) & ~(size_t)15;
    for (struct block *b = heap; b; b = b->next) {
        if (b->free && b->size >= n) {
            b->free = 0;
            return b + 1;
        }
    }
    struct block *b = sbrk(sizeof(struct block) + n);
    if ((int64_t)b == -1)
        return 0;
    b->size = n;
    b->free = 0;
    b->next = heap;
    heap = b;
    return b + 1;
}

void free(void *p) {
    if (p)
        ((struct block *)p - 1)->free = 1;
}

uint64_t __stack_chk_guard = 0x2f8c71e05b3d9a64ULL;

__attribute__((noreturn, no_stack_protector)) void __stack_chk_fail(void) {
    static const char msg[] = "*** stack smashing detected: process terminated\n";
    write(2, msg, sizeof msg - 1);
    exit(134);
}
