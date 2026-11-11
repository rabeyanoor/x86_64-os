#include "../lib/libc.h"

int main(int argc, char **argv) {
    int k = argc > 1 ? atoi(argv[1]) : 3;
    if (k <= 0)
        k = 3;
    uint64_t start = uptime_ms();
    double acc = 0, step = k;
    uint64_t expect = 0;
    for (uint64_t i = 0; i < 3000000; i++) {
        acc += (double)(i % 7) * step;
        expect += (i % 7) * k;
    }
    double pi = 0, sign = 1;
    for (int i = 0; i < 1000000; i++) {
        pi += sign / (2 * i + 1);
        sign = -sign;
    }
    pi *= 4;
    double root = __builtin_sqrt(2.0 * k);
    int ok = acc == (double)expect && root * root > 2.0 * k - 1e-9 && root * root < 2.0 * k + 1e-9;
    printf("fpu %d: sum %.1f, pi %.6f, sqrt(%d) %.6f, %lu ms: %s\n",
           k, acc, pi, 2 * k, root, uptime_ms() - start, ok ? "ok" : "CORRUPTED");
    return ok ? 0 : 1;
}
