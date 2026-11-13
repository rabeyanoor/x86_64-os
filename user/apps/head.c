#include <libc.h>

int main(int argc, char **argv) {
    int lines = 10, i = 1;
    if (i + 1 < argc && strcmp(argv[i], "-n") == 0) {
        lines = atoi(argv[i + 1]);
        i += 2;
    }
    int fd = i < argc ? open_input(argv[i], "head") : 0;
    if (fd < 0)
        return 1;
    struct reader r;
    char line[512];
    reader_init(&r, fd);
    for (int n = 0; n < lines && read_line(&r, line, sizeof line) >= 0; n++)
        printf("%s\n", line);
    return 0;
}
