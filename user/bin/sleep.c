#include "../lib/libc.h"

int main(int argc, char **argv) {
    int secs = argc > 1 ? atoi(argv[1]) : 1;
    sleep_ms((uint64_t)secs * 1000);
    return 0;
}
