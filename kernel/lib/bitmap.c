#include <lib/bitmap.h>

uint64_t bitmap_find_clear(const uint8_t *map, uint64_t bits, uint64_t start) {
    for (uint64_t n = 0; n < bits; n++) {
        uint64_t i = (start + n) % bits;
        if (map[i / 8] == 0xFF) {
            n += 7 - (i % 8);
            continue;
        }
        if (!bitmap_test(map, i))
            return i;
    }
    return bits;
}

uint64_t bitmap_find_run(const uint8_t *map, uint64_t bits, uint64_t count) {
    uint64_t run = 0;
    for (uint64_t i = 1; i < bits; i++) {
        run = bitmap_test(map, i) ? 0 : run + 1;
        if (run == count)
            return i + 1 - count;
    }
    return bits;
}
