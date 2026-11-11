#include <libc.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: cat <file>...");
        return 1;
    }
    int status = 0;
    char buf[512];
    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_READ);
        if (fd < 0) {
            printf("cat: %s: %s\n", argv[i], strerror(errno));
            status = 1;
            continue;
        }
        int64_t n;
        while ((n = read(fd, buf, sizeof buf)) > 0)
            write(1, buf, n);
        close(fd);
    }
    return status;
}
