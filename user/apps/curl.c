#include <libc.h>

int main(int argc, char **argv) {
    const char *url = 0, *file = 0;
    int verbose = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)
            file = argv[++i];
        else if (strcmp(argv[i], "-v") == 0)
            verbose = 1;
        else if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "-L") == 0)
            continue;
        else
            url = argv[i];
    }
    if (!url) {
        puts("usage: curl [-v] [-o file] URL");
        puts("  prints an http:// or https:// address, or saves it with -o");
        return 1;
    }
    int out = file ? open(file, O_CREATE | O_TRUNC) : 1;
    if (out < 0) {
        printf("curl: %s: %s\n", file, strerror(errno));
        return 1;
    }
    char status[96];
    int64_t n = http_get(url, out, status, sizeof status, verbose ? 1 : file ? 2 : 0);
    if (file)
        close(out);
    if (n < 0) {
        printf("curl: %s\n", strerror(errno));
        return 1;
    }
    if (verbose || file)
        printf("%s, %ld bytes\n", status, n);
    return strstr(status, " 200 ") ? 0 : 22;
}
