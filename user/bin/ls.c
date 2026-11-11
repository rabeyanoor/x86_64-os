#include "../lib/libc.h"

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "/";
    struct dirent d;
    uint64_t i = 0;
    int r;
    while ((r = readdir(dir, i, &d)) == 1) {
        if (d.type == DT_DIR)
            printf("%s/\n", d.name);
        else
            printf("%-20s %lu bytes\n", d.name, d.size);
        i++;
    }
    if (r < 0) {
        printf("ls: %s: no such directory\n", dir);
        return 1;
    }
    return 0;
}
