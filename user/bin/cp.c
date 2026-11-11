#include "../lib/libc.h"

int main(int argc, char **argv) {
    if (argc != 3) {
        printf("usage: cp SOURCE DEST\n");
        return 1;
    }
    int in = open(argv[1], O_READ);
    if (in < 0) {
        printf("cp: %s: no such file\n", argv[1]);
        return 1;
    }
    const char *dest = argv[2];
    char path[256];
    struct dirent st;
    if (stat(dest, &st) == 0 && st.type == DT_DIR) {
        const char *base = argv[1];
        for (const char *p = argv[1]; *p; p++)
            if (*p == '/')
                base = p + 1;
        snprintf(path, sizeof path, "%s/%s", dest, base);
        dest = path;
    }
    int out = open(dest, O_CREATE | O_TRUNC);
    if (out < 0) {
        printf("cp: cannot create %s\n", dest);
        close(in);
        return 1;
    }
    char buf[1024];
    int64_t n, total = 0;
    while ((n = read(in, buf, sizeof buf)) > 0) {
        if (write(out, buf, n) != n) {
            printf("cp: write failed\n");
            break;
        }
        total += n;
    }
    close(in);
    close(out);
    return n < 0 ? 1 : 0;
}
