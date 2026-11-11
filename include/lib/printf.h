#pragma once

#include <stdarg.h>
#include <stddef.h>

void kformat(void (*out)(void *ctx, char c), void *ctx, const char *fmt, va_list ap);
int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
__attribute__((format(printf, 3, 4))) int ksnprintf(char *buf, size_t size, const char *fmt, ...);
