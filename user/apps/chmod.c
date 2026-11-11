#include <libc.h>

int main(int argc, char **argv) {
    if (argc != 3) {
        puts("usage: chmod <mode in octal, e.g. 644> <path>");
        return 1;
    }
    if (chmod(argv[2], (uint32_t)strtol(argv[1], 0, 8)) < 0) {
        printf("chmod: %s: %s\n", argv[2], strerror(errno));
        return 1;
    }
    return 0;
}
