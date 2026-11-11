#include <libc.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: touch <file>...");
        return 1;
    }
    int status = 0;
    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_CREATE);
        if (fd < 0) {
            printf("touch: cannot create %s: %s\n", argv[i], strerror(errno));
            status = 1;
            continue;
        }
        close(fd);
    }
    return status;
}
