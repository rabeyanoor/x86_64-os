#include <libc.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        puts("usage: stat <path>");
        return 1;
    }
    struct dirent d;
    if (stat(argv[1], &d) < 0) {
        printf("stat: %s: %s\n", argv[1], strerror(errno));
        return 1;
    }
    char when[24];
    format_time(d.mtime, when, sizeof when);
    printf("  File: %s\n", argv[1]);
    printf("  Type: %s\n", d.type == DT_DIR ? "directory" : d.type == DT_DEV ? "device" : "regular file");
    printf("  Size: %lu bytes\n", d.size);
    printf("  Mode: %03o\n", d.mode);
    printf(" Owner: %s (uid %d)\n", user_name(d.uid), d.uid);
    printf("Modify: %s UTC\n", when);
    return 0;
}
