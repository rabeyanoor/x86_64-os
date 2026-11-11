#include "../lib/libc.h"

int main(void) {
    uint64_t s = uptime_ms() / 1000;
    printf("up %lu:%02lu:%02lu\n", s / 3600, s / 60 % 60, s % 60);
    return 0;
}
