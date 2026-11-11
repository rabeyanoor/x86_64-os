#include "../lib/libc.h"

int main(int argc, char **argv) {
    int rounds = argc > 1 ? atoi(argv[1]) : 50;
    char *args[] = { "echo", "-", 0 };
    uint64_t before = free_kb();
    for (int i = 0; i < rounds; i++) {
        int pid = exec("/bin/echo", args);
        if (pid < 0 || wait(pid) != 0) {
            printf("stress: run %d failed\n", i);
            return 1;
        }
    }
    uint64_t after = free_kb();
    printf("stress: %d processes, free %lu KB -> %lu KB\n", rounds, before, after);
    return 0;
}
