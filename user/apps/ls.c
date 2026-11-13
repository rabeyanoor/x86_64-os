#include <libc.h>

static void mode_string(const struct dirent *d, char *out) {
    out[0] = d->type == DT_DIR ? 'd' : d->type == DT_DEV ? 'c' : '-';
    const char *rwx = "rwxrwxrwx";
    uint32_t bits[9] = { 0400, 0200, 0100, 040, 020, 010, 04, 02, 01 };
    for (int i = 0; i < 9; i++)
        out[1 + i] = d->mode & bits[i] ? rwx[i] : '-';
    if (d->mode & 04000)
        out[3] = out[3] == 'x' ? 's' : 'S';
    out[10] = 0;
}

static void show(const struct dirent *d, int lng) {
    if (!lng) {
        printf("%s%s\n", d->name, d->type == DT_DIR ? "/" : "");
        return;
    }
    char mode[11], when[24];
    mode_string(d, mode);
    format_time(d->mtime, when, sizeof when);
    printf("%s %-5s %8lu %s %s%s\n", mode, user_name(d->uid), d->size, when,
           d->name, d->type == DT_DIR ? "/" : "");
}

int main(int argc, char **argv) {
    int lng = 0;
    const char *dir = ".";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-l") == 0)
            lng = 1;
        else
            dir = argv[i];
    }
    struct dirent d;
    if (stat(dir, &d) == 0 && d.type != DT_DIR) {
        show(&d, lng);
        return 0;
    }
    int r;
    for (uint64_t i = 0; (r = readdir(dir, i, &d)) == 1; i++)
        show(&d, lng);
    if (r < 0) {
        printf("ls: %s: %s\n", dir, strerror(errno));
        return 1;
    }
    return 0;
}
