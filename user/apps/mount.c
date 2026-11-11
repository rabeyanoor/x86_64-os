#include <libc.h>

int main(int argc, char **argv) {
    if (argc == 1) {
        struct mount_info m;
        for (int i = 0; mounts(i, &m) == 1; i++)
            printf("%-10s on %-8s type %s\n", m.source, m.target, m.type);
        return 0;
    }
    if (argc != 4) {
        puts("usage: mount [<source> <directory> <type>]   e.g. mount /dev/vda /disk fat32");
        return 1;
    }
    if (mount(argv[1], argv[2], argv[3]) < 0) {
        printf("mount: %s: %s\n", argv[2], strerror(errno));
        return 1;
    }
    return 0;
}
