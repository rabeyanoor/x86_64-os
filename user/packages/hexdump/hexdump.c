#include <libc.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: hexdump <file>");
        return 1;
    }
    int fd = open(argv[1], O_READ);
    if (fd < 0) {
        printf("hexdump: %s: %s\n", argv[1], strerror(errno));
        return 1;
    }
    uint8_t buf[16];
    uint64_t off = 0;
    int64_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        char line[96];
        int k = snprintf(line, sizeof line, "%08lx  ", off);
        for (int i = 0; i < 16; i++)
            k += i < n ? snprintf(line + k, sizeof line - k, "%02x ", buf[i])
                       : snprintf(line + k, sizeof line - k, "   ");
        line[k++] = ' ';
        line[k++] = '|';
        for (int i = 0; i < n; i++)
            line[k++] = buf[i] >= 32 && buf[i] < 127 ? (char)buf[i] : '.';
        line[k++] = '|';
        line[k++] = '\n';
        write(1, line, k);
        off += (uint64_t)n;
    }
    close(fd);
    printf("%08lx\n", off);
    return n < 0;
}
