#include <libc.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: wget http://host[:port]/path [output file]");
        return 1;
    }
    int out = 1;
    if (argc > 2 && (out = open(argv[2], O_CREATE | O_TRUNC)) < 0) {
        printf("wget: %s: %s\n", argv[2], strerror(errno));
        return 1;
    }
    char status[64];
    int64_t n = http_get(argv[1], out, status, sizeof status, 1);
    if (out != 1)
        close(out);
    if (n < 0) {
        printf("wget: %s\n", strerror(errno));
        return 1;
    }
    printf("\n%s, %ld bytes received\n", status, n);
    return strstr(status, " 200 ") ? 0 : 1;
}
