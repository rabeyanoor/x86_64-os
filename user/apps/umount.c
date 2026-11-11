#include <libc.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        puts("usage: umount <directory>");
        return 1;
    }
    if (umount(argv[1]) < 0) {
        printf("umount: %s: %s\n", argv[1], strerror(errno));
        return 1;
    }
    return 0;
}
