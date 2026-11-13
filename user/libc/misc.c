#include "libc.h"

const char *strerror(int err) {
    switch (err) {
    case EPERM: return "operation not permitted";
    case ENOENT: return "no such file or directory";
    case ESRCH: return "no such process";
    case EIO: return "input/output error";
    case ENOEXEC: return "not an executable";
    case EBADF: return "bad file descriptor";
    case ECHILD: return "no child process";
    case ENOMEM: return "out of memory";
    case EACCES: return "permission denied";
    case EFAULT: return "bad address";
    case EBUSY: return "device or resource busy";
    case EEXIST: return "file exists";
    case ENOTDIR: return "not a directory";
    case EISDIR: return "is a directory";
    case EINVAL: return "invalid argument";
    case EMFILE: return "too many open files";
    case ENOSPC: return "no space left on device";
    case ENOSYS: return "function not implemented";
    case ENOTEMPTY: return "directory not empty";
    case ETIMEDOUT: return "timed out";
    case ECONNREFUSED: return "connection refused";
    case EHOSTUNREACH: return "host unreachable";
    case EDEADLK: return "deadlock avoided";
    case EINTR: return "interrupted";
    case ESPIPE: return "illegal seek";
    case EPIPE: return "broken pipe";
    case ENODEV: return "no such device";
    case ENOTSOCK: return "not a socket";
    case ENOTCONN: return "not connected";
    default: return "unknown error";
    }
}

void perror(const char *what) {
    printf("%s: %s\n", what, strerror(errno));
}

const char *state_name(int state) {
    static const char *names[] = { "NEW", "READY", "RUNNING", "BLOCKED", "BLOCKED", "TERMINATED", "STOPPED" };
    return state >= 0 && state <= PROC_STOPPED ? names[state] : "?";
}

const char *user_name(int uid) {
    return uid == UID_ROOT ? "root" : uid == UID_USER ? "user" : "?";
}

void format_time(uint32_t t, char *out, int size) {
    static const int mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    uint32_t days = t / 86400, secs = t % 86400;
    int year = 1970;
    for (;;) {
        int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
        uint32_t len = leap ? 366 : 365;
        if (days < len)
            break;
        days -= len;
        year++;
    }
    int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    int month = 0;
    while (month < 11) {
        uint32_t len = mdays[month] + (month == 1 && leap);
        if (days < len)
            break;
        days -= len;
        month++;
    }
    snprintf(out, size, "%d-%02d-%02d %02d:%02d", year, month + 1, (int)days + 1,
             (int)(secs / 3600), (int)(secs / 60 % 60));
}

void format_ip(uint32_t ip, char *out) {
    snprintf(out, 16, "%u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
}

char *strstr(const char *h, const char *n) {
    size_t len = strlen(n);
    for (; *h; h++)
        if (strncmp(h, n, len) == 0)
            return (char *)h;
    return len ? 0 : (char *)h;
}

char *strchr(const char *s, int c) {
    for (; *s; s++)
        if (*s == (char)c)
            return (char *)s;
    return c == 0 ? (char *)s : 0;
}

char *strncpy(char *d, const char *s, size_t n) {
    size_t i = 0;
    for (; i < n && s[i]; i++)
        d[i] = s[i];
    for (; i < n; i++)
        d[i] = 0;
    return d;
}

void *memmove(void *d, const void *s, size_t n) {
    unsigned char *dd = d;
    const unsigned char *ss = s;
    if (dd < ss)
        for (size_t i = 0; i < n; i++)
            dd[i] = ss[i];
    else
        for (size_t i = n; i > 0; i--)
            dd[i - 1] = ss[i - 1];
    return d;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i])
            return x[i] - y[i];
    return 0;
}

int64_t strtol(const char *s, char **end, int base) {
    int64_t v = 0;
    int neg = 0;
    while (*s == ' ')
        s++;
    if (*s == '-' || *s == '+')
        neg = *s++ == '-';
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        base = 16;
    }
    if (base == 0)
        base = s[0] == '0' && s[1] ? 8 : 10;
    for (;;) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'z') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') d = *s - 'A' + 10;
        else break;
        if (d >= base)
            break;
        v = v * base + d;
        s++;
    }
    if (end)
        *end = (char *)s;
    return neg ? -v : v;
}

void reader_init(struct reader *r, int fd) {
    r->fd = fd;
    r->pos = r->len = 0;
}

int64_t read_line(struct reader *r, char *line, uint64_t size) {
    uint64_t n = 0;
    for (;;) {
        if (r->pos == r->len) {
            int64_t got = read(r->fd, r->buf, sizeof r->buf);
            if (got <= 0) {
                if (n == 0)
                    return got < 0 ? got : -1;
                break;
            }
            r->pos = 0;
            r->len = (int)got;
        }
        char c = r->buf[r->pos++];
        if (c == '\n')
            break;
        if (n + 1 < size)
            line[n++] = c;
    }
    line[n] = 0;
    return n;
}

int open_input(const char *name, const char *prog) {
    if (strcmp(name, "-") == 0)
        return 0;
    int fd = open(name, O_READ);
    if (fd < 0)
        printf("%s: %s: %s\n", prog, name, strerror(errno));
    return fd;
}
