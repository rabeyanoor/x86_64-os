#include <stdint.h>
#include <stdbool.h>
#include <lib/kprintf.h>
#include <drivers/serial.h>
#include <gui/console.h>
#include <arch/x86_64/io.h>

struct sink {
    void (*put)(struct sink *s, char c);
    char *buf;
    size_t size, len;
};

static void put_screen(struct sink *s, char c) {
    (void)s;
    serial_putc(c);
    console_putc(c);
}

static void put_buf(struct sink *s, char c) {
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
            s->put(s, '-');
        while (n)
            s->put(s, tmp[--n]);
        for (; total < width; total++)
            s->put(s, ' ');
        return;
    }
    if (neg && pad == '0')
        s->put(s, '-');
    for (; total < width; total++)
        s->put(s, pad);
    if (neg && pad != '0')
        s->put(s, '-');
    while (n)
        s->put(s, tmp[--n]);
}

static void format(struct sink *s, const char *fmt, va_list ap) {
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            s->put(s, *fmt);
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
            s->put(s, '0');
            s->put(s, 'x');
            put_num(s, (uint64_t)va_arg(ap, void *), 16, false, 16, '0', false, false);
            break;
        case 'c':
            s->put(s, (char)va_arg(ap, int));
            break;
        case 's': {
            const char *str = va_arg(ap, const char *);
            if (!str)
                str = "(null)";
            int len = 0;
            while (str[len])
                len++;
            if (!left)
                for (int i = len; i < width; i++) s->put(s, ' ');
            while (*str)
                s->put(s, *str++);
            if (left)
                for (int i = len; i < width; i++) s->put(s, ' ');
            break;
        }
        case '%':
            s->put(s, '%');
            break;
        case '\0':
            return;
        default:
            s->put(s, '%');
            s->put(s, *fmt);
        }
    }
}

void kvprintf(const char *fmt, va_list ap) {
    struct sink s = { .put = put_screen };
    uint64_t flags = irq_save();
    format(&s, fmt, ap);
    irq_restore(flags);
}

void kprintf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
}

int ksnprintf(char *buf, size_t size, const char *fmt, ...) {
    struct sink s = { .put = put_buf, .buf = buf, .size = size };
    va_list ap;
    va_start(ap, fmt);
    format(&s, fmt, ap);
    va_end(ap);
    if (size)
        buf[s.len < size ? s.len : size - 1] = '\0';
    return (int)s.len;
}

void panic(const char *fmt, ...) {
    cli();
    console_hook = 0;
    kprintf("\n*** KERNEL PANIC: ");
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
    kprintf("\n");
    halt_forever();
}
