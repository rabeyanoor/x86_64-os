#pragma once

#include <stdint.h>

static inline void bitmap_set(uint8_t *map, uint64_t i) { map[i / 8] |= 1 << (i % 8); }
static inline void bitmap_clear(uint8_t *map, uint64_t i) { map[i / 8] &= ~(1 << (i % 8)); }
static inline int bitmap_test(const uint8_t *map, uint64_t i) { return map[i / 8] & (1 << (i % 8)); }

uint64_t bitmap_find_clear(const uint8_t *map, uint64_t bits, uint64_t start);
uint64_t bitmap_find_run(const uint8_t *map, uint64_t bits, uint64_t count);
