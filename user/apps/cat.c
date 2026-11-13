#include <libc.h>

static char copy(int fd) {
    char buf[512];
    char last = '\n';
    int64_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        if (write(1, buf, n) < 0)
            break;
        last = buf[n - 1];
    }
    return last;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        copy(0);
        return 0;
    }
    int status = 0;
    for (int i = 1; i < argc; i++) {
        int fd = open_input(argv[i], "cat");
        if (fd < 0) {
            status = 1;
            continue;
        }
        if (copy(fd) != '\n' && fd != 0)
            write(1, "\n", 1);
        if (fd != 0)
            close(fd);
    }
    return status;
}
