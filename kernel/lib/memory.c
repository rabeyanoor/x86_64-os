#include <lib/string.h>

void *memset(void *dest, int c, size_t n) {
    void *d = dest;
    asm volatile ("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return dest;
}

void *memcpy(void *restrict dest, const void *restrict src, size_t n) {
    void *d = dest;
    asm volatile ("rep movsb" : "+D"(d), "+S"(src), "+c"(n) : : "memory");
    return dest;
}

void *memmove(void *dest, const void *src, size_t n) {
    unsigned char *d = dest;
    const unsigned char *s = src;
    if (d == s || n == 0)
        return dest;
    if (d < s || d >= s + n)
        return memcpy(dest, src, n);
    d += n - 1;
    s += n - 1;
    asm volatile ("std; rep movsb; cld" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return dest;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i])
            return x[i] - y[i];
    return 0;
}
