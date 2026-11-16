#include <libc.h>

static uint64_t octal(const char *s, int len) {
    uint64_t v = 0;
    for (int i = 0; i < len && s[i] >= '0' && s[i] <= '7'; i++)
        v = v * 8 + (uint64_t)(s[i] - '0');
    return v;
}

static void put_octal(char *dst, int len, uint64_t v) {
    dst[len - 1] = 0;
    for (int i = len - 2; i >= 0; i--) {
        dst[i] = (char)('0' + (v & 7));
        v >>= 3;
    }
}

static int write_header(int fd, const char *name, uint64_t size, int dir) {
    char h[512];
    memset(h, 0, sizeof h);
    if (strlen(name) > 99) {
        printf("tar: %s: name too long, skipped\n", name);
        return -1;
    }
    strcpy(h, name);
    put_octal(h + 100, 8, dir ? 0755 : 0644);
    put_octal(h + 108, 8, (uint64_t)getuid());
    put_octal(h + 116, 8, (uint64_t)getuid());
    put_octal(h + 124, 12, size);
    put_octal(h + 136, 12, 0);
    h[156] = dir ? '5' : '0';
    memcpy(h + 257, "ustar", 6);
    memcpy(h + 263, "00", 2);
    memset(h + 148, ' ', 8);
    uint32_t sum = 0;
    for (int i = 0; i < 512; i++)
        sum += (uint8_t)h[i];
    put_octal(h + 148, 7, sum);
    h[155] = ' ';
    return write(fd, h, 512) == 512 ? 0 : -1;
}

static int add(int out, const char *path, int depth) {
    struct dirent st;
    if (stat(path, &st) < 0) {
        printf("tar: %s: %s\n", path, strerror(errno));
        return 1;
    }
    if (st.type == DT_DIR) {
        char name[128];
        snprintf(name, sizeof name, "%s/", path);
        if (write_header(out, name, 0, 1))
            return 1;
        int bad = 0;
        struct dirent d;
        for (int i = 0; depth < 8 && readdir(path, i, &d) == 1; i++) {
            char child[128];
            snprintf(child, sizeof child, "%s/%s", path, d.name);
            bad |= add(out, child, depth + 1);
        }
        return bad;
    }
    if (write_header(out, path, st.size, 0))
        return 1;
    int in = open(path, O_READ);
    if (in < 0)
        return 1;
    char buf[512];
    uint64_t left = st.size;
    while (left) {
        memset(buf, 0, sizeof buf);
        int64_t n = read(in, buf, left < 512 ? left : 512);
        if (n <= 0)
            break;
        write(out, buf, 512);
        left -= (uint64_t)n;
    }
    close(in);
    printf("a %s\n", path);
    return left != 0;
}

static int safe(const char *name) {
    if (!name[0] || name[0] == '/')
        return 0;
    for (const char *p = name; *p; p++)
        if (p[0] == '.' && p[1] == '.' && (p == name || p[-1] == '/') && (p[2] == '/' || p[2] == 0))
            return 0;
    return 1;
}

static void make_parents(const char *path) {
    char dir[128];
    strncpy(dir, path, sizeof dir - 1);
    dir[sizeof dir - 1] = 0;
    for (char *p = dir + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
            mkdir(dir);
            *p = '/';
        }
}

static int read_archive(const char *file, int extract) {
    int fd = open(file, O_READ);
    if (fd < 0) {
        printf("tar: %s: %s\n", file, strerror(errno));
        return 1;
    }
    char h[512], buf[512];
    int bad = 0;
    while (read(fd, h, 512) == 512 && h[0]) {
        uint64_t size = octal(h + 124, 12), blocks = (size + 511) / 512;
        char name[101];
        memcpy(name, h, 100);
        name[100] = 0;
        char *rel = name;
        while (rel[0] == '.' && rel[1] == '/')
            rel += 2;
        int out = -1;
        if (!extract) {
            printf("%s\n", rel);
        } else if (!safe(rel)) {
            printf("tar: %s: unsafe name, skipped\n", rel);
            bad = 1;
        } else if (h[156] == '5') {
            make_parents(rel);
            mkdir(rel);
        } else {
            make_parents(rel);
            out = open(rel, O_CREATE | O_TRUNC);
            if (out < 0) {
                printf("tar: %s: %s\n", rel, strerror(errno));
                bad = 1;
            } else {
                printf("x %s\n", rel);
            }
        }
        uint64_t left = size;
        for (uint64_t b = 0; b < blocks; b++) {
            if (read(fd, buf, 512) != 512) {
                bad = 1;
                break;
            }
            if (out >= 0) {
                uint64_t n = left < 512 ? left : 512;
                write(out, buf, n);
                left -= n;
            }
        }
        if (out >= 0)
            close(out);
    }
    close(fd);
    return bad;
}

int main(int argc, char **argv) {
    if (argc >= 4 && strcmp(argv[1], "cf") == 0) {
        int out = open(argv[2], O_CREATE | O_TRUNC);
        if (out < 0) {
            printf("tar: %s: %s\n", argv[2], strerror(errno));
            return 1;
        }
        int bad = 0;
        for (int i = 3; i < argc; i++)
            bad |= add(out, argv[i], 0);
        char zero[512];
        memset(zero, 0, sizeof zero);
        write(out, zero, 512);
        write(out, zero, 512);
        close(out);
        return bad;
    }
    if (argc == 3 && strcmp(argv[1], "tf") == 0)
        return read_archive(argv[2], 0);
    if (argc == 3 && strcmp(argv[1], "xf") == 0)
        return read_archive(argv[2], 1);
    puts("usage: tar cf <archive> <file|folder>... | tf <archive> | xf <archive>");
    return 1;
}
