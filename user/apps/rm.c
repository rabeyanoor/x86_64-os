#include <libc.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: rm <path>...");
        return 1;
    }
    int status = 0;
    for (int i = 1; i < argc; i++) {
        if (unlink(argv[i]) < 0) {
            printf("rm: cannot remove %s: %s\n", argv[i], strerror(errno));
            status = 1;
        }
    }
    return status;
}
