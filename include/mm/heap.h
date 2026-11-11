#pragma once

#include <stddef.h>

void heap_init(void);
void *kmalloc(size_t size);
void *kzalloc(size_t size);
void kfree(void *ptr);
size_t heap_used(void);
size_t heap_size(void);
void heap_selftest(void);
