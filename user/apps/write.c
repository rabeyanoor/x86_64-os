#include <libc.h>

int main(int argc, char **argv) {
    if (argc < 3) {
        puts("usage: write <file> <text>...   (write -a appends)");
        return 1;
    }
    int first = 1, flags = O_CREATE | O_TRUNC;
    if (strcmp(argv[1], "-a") == 0) {
        flags = O_CREATE | O_APPEND;
        first = 2;
    }
    if (argc < first + 2) {
        puts("usage: write <file> <text>...");
        return 1;
    }
    int fd = open(argv[first], flags);
    if (fd < 0) {
        printf("write: cannot open %s: %s\n", argv[first], strerror(errno));
        return 1;
    }
    for (int i = first + 1; i < argc; i++) {
        if (i > first + 1)
            write(fd, " ", 1);
        write(fd, argv[i], strlen(argv[i]));
    }
    write(fd, "\n", 1);
    close(fd);
    return 0;
}
