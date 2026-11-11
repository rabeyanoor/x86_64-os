#include <stdint.h>
#include <stdbool.h>
#include <lib/printf.h>

struct sink {
    void (*out)(void *ctx, char c);
    void *ctx;
    char *buf;
    size_t size, len;
};

static void sink_put(struct sink *s, char c) {
    if (s->out) {
        s->out(s->ctx, c);
        return;
    }
    if (s->len + 1 < s->size)
        s->buf[s->len] = c;
    s->len++;
}

static void put_num(struct sink *s, uint64_t v, int base, bool neg,
                    int width, char pad, bool upper, bool left) {
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = digits[v % base];
        v /= base;
    } while (v);
    int total = n + (neg ? 1 : 0);
    if (left) {
        if (neg)
            sink_put(s, '-');
        while (n)
            sink_put(s, tmp[--n]);
        for (; total < width; total++)
            sink_put(s, ' ');
        return;
    }
    if (neg && pad == '0')
        sink_put(s, '-');
    for (; total < width; total++)
        sink_put(s, pad);
    if (neg && pad != '0')
        sink_put(s, '-');
    while (n)
        sink_put(s, tmp[--n]);
}

static void format(struct sink *s, const char *fmt, va_list ap) {
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            sink_put(s, *fmt);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0, longs = 0;
        bool left = false;
        if (*fmt == '-') { left = true; fmt++; }
        if (*fmt == '0') { pad = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l') { longs++; fmt++; }
        if (*fmt == 'z') { longs = 2; fmt++; }

        switch (*fmt) {
        case 'd':
        case 'i': {
            int64_t v = longs ? va_arg(ap, int64_t) : va_arg(ap, int);
            put_num(s, v < 0 ? -(uint64_t)v : (uint64_t)v, 10, v < 0, width, pad, false, left);
            break;
        }
        case 'u':
            put_num(s, longs ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 10, false, width, pad, false, left);
            break;
        case 'x':
        case 'X':
            put_num(s, longs ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 16, false, width, pad, *fmt == 'X', left);
            break;
        case 'p':
            sink_put(s, '0');
            sink_put(s, 'x');
            put_num(s, (uint64_t)va_arg(ap, void *), 16, false, 16, '0', false, false);
            break;
        case 'c':
            sink_put(s, (char)va_arg(ap, int));
            break;
        case 's': {
            const char *str = va_arg(ap, const char *);
            if (!str)
                str = "(null)";
            int len = 0;
            while (str[len])
                len++;
            if (!left)
                for (int i = len; i < width; i++) sink_put(s, ' ');
            while (*str)
                sink_put(s, *str++);
            if (left)
                for (int i = len; i < width; i++) sink_put(s, ' ');
            break;
        }
        case '%':
            sink_put(s, '%');
            break;
        case '\0':
            return;
        default:
            sink_put(s, '%');
            sink_put(s, *fmt);
        }
    }
}

void kformat(void (*out)(void *ctx, char c), void *ctx, const char *fmt, va_list ap) {
    struct sink s = { .out = out, .ctx = ctx };
    format(&s, fmt, ap);
}

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    struct sink s = { .buf = buf, .size = size };
    format(&s, fmt, ap);
    if (size)
        buf[s.len < size ? s.len : size - 1] = '\0';
    return (int)s.len;
}

int ksnprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = kvsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
