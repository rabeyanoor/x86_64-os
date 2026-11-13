#include <libc.h>

static uint64_t total[3];
static int show[3] = { 1, 1, 1 };

static void print(const uint64_t *c, const char *name) {
    for (int i = 0; i < 3; i++)
        if (show[i])
            printf("%7d ", (int)c[i]);
    printf("%s\n", name ? name : "");
}

static void count(int fd, const char *name) {
    char buf[512];
    uint64_t c[3] = { 0, 0, 0 };
    int in_word = 0;
    int64_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        for (int64_t i = 0; i < n; i++) {
            char ch = buf[i];
            if (ch == '\n')
                c[0]++;
            int space = ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r';
            if (!space && !in_word)
                c[1]++;
            in_word = !space;
        }
        c[2] += n;
    }
    for (int i = 0; i < 3; i++)
        total[i] += c[i];
    print(c, name);
}

int main(int argc, char **argv) {
    int first = 1;
    if (argc > 1 && argv[1][0] == '-' && argv[1][1]) {
        show[0] = show[1] = show[2] = 0;
        for (const char *o = argv[1] + 1; *o; o++) {
            if (*o == 'l')
                show[0] = 1;
            else if (*o == 'w')
                show[1] = 1;
            else if (*o == 'c')
                show[2] = 1;
            else {
                printf("wc: unknown option -%c\n", *o);
                return 2;
            }
        }
        first = 2;
    }
    if (argc <= first) {
        count(0, 0);
        return 0;
    }
    int status = 0;
    for (int i = first; i < argc; i++) {
        int fd = open_input(argv[i], "wc");
        if (fd < 0) {
            status = 1;
            continue;
        }
        count(fd, argv[i]);
        if (fd != 0)
            close(fd);
    }
    if (argc - first > 1)
        print(total, "total");
    return status;
}
