#include <libc.h>

static int invert, numbers, count_only, matched;

static void scan(int fd, const char *pattern, const char *name) {
    struct reader r;
    char line[512];
    int64_t n;
    int lineno = 0, hits = 0;
    reader_init(&r, fd);
    while ((n = read_line(&r, line, sizeof line)) >= 0) {
        lineno++;
        if ((strstr(line, pattern) != 0) == invert)
            continue;
        hits++;
        if (count_only)
            continue;
        if (name)
            printf("%s:", name);
        if (numbers)
            printf("%d:", lineno);
        printf("%s\n", line);
    }
    if (count_only) {
        if (name)
            printf("%s:", name);
        printf("%d\n", hits);
    }
    if (hits)
        matched = 1;
}

int main(int argc, char **argv) {
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        for (const char *o = argv[i] + 1; *o; o++) {
            if (*o == 'v')
                invert = 1;
            else if (*o == 'n')
                numbers = 1;
            else if (*o == 'c')
                count_only = 1;
            else {
                printf("grep: unknown option -%c\n", *o);
                return 2;
            }
        }
    }
    if (i >= argc) {
        puts("usage: grep [-v] [-n] [-c] <text> [file...]");
        return 2;
    }
    const char *pattern = argv[i++];
    if (i >= argc) {
        scan(0, pattern, 0);
        return matched ? 0 : 1;
    }
    int files = argc - i, status = 0;
    for (; i < argc; i++) {
        int fd = open_input(argv[i], "grep");
        if (fd < 0) {
            status = 2;
            continue;
        }
        scan(fd, pattern, files > 1 ? argv[i] : 0);
        if (fd != 0)
            close(fd);
    }
    return status ? status : matched ? 0 : 1;
}
