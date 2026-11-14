#pragma once

#include <stdarg.h>
#include <stddef.h>
#include <lib/printf.h>

__attribute__((format(printf, 1, 2))) void kprintf(const char *fmt, ...);
void kvprintf(const char *fmt, va_list ap);
uint64_t klog_copy(char *out, uint64_t size);
__attribute__((noreturn, format(printf, 1, 2))) void panic(const char *fmt, ...);
