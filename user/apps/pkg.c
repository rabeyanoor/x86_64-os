#include <libc.h>

#define REPO   "/var/pkg"
#define PREFIX "/usr/local"
#define DB     "/usr/local/share/pkg"

struct manifest {
    char name[32], version[16], description[96];
};

struct archive {
    uint8_t *data;
    uint64_t size;
};

static uint64_t octal(const char *s, int len) {
    uint64_t v = 0;
    for (int i = 0; i < len && s[i] >= '0' && s[i] <= '7'; i++)
        v = v * 8 + (uint64_t)(s[i] - '0');
    return v;
}

static int load(const char *path, struct archive *a) {
    struct dirent st;
    if (stat(path, &st) < 0 || st.type != DT_FILE)
        return -1;
    a->data = malloc(st.size + 1);
    if (!a->data)
        return -1;
    int fd = open(path, O_READ);
    if (fd < 0) {
        free(a->data);
        return -1;
    }
    int64_t n = read(fd, a->data, st.size);
    close(fd);
    a->size = n > 0 ? (uint64_t)n : 0;
    if (a->size != st.size) {
        free(a->data);
        return -1;
    }
    return 0;
}

typedef int (*entry_fn)(const char *name, const uint8_t *data, uint64_t size, void *ctx);

static int each(struct archive *a, entry_fn fn, void *ctx) {
    uint64_t off = 0;
    while (off + 512 <= a->size && a->data[off]) {
        const char *h = (const char *)a->data + off;
        if (memcmp(h + 257, "ustar", 5) != 0)
            return -1;
        uint64_t size = octal(h + 124, 12);
        char name[101];
        memcpy(name, h, 100);
        name[100] = 0;
        char *n = name;
        while (n[0] == '.' && n[1] == '/')
            n += 2;
        if ((h[156] == '0' || h[156] == 0) && *n && off + 512 + size <= a->size) {
            int r = fn(n, a->data + off + 512, size, ctx);
            if (r)
                return r;
        }
        off += 512 + ((size + 511) & ~511ULL);
    }
    return 0;
}

static void field(const char *text, uint64_t len, const char *key, char *out, int size) {
    uint64_t klen = strlen(key);
    out[0] = 0;
    for (uint64_t i = 0; i + klen < len; i++) {
        if ((i == 0 || text[i - 1] == '\n') && strncmp(text + i, key, klen) == 0 && text[i + klen] == '=') {
            int n = 0;
            for (uint64_t j = i + klen + 1; j < len && text[j] != '\n' && n < size - 1; j++)
                out[n++] = text[j];
            out[n] = 0;
            return;
        }
    }
}

static int manifest_fn(const char *name, const uint8_t *data, uint64_t size, void *ctx) {
    if (strcmp(name, "MANIFEST") != 0)
        return 0;
    struct manifest *m = ctx;
    field((const char *)data, size, "name", m->name, sizeof m->name);
    field((const char *)data, size, "version", m->version, sizeof m->version);
    field((const char *)data, size, "description", m->description, sizeof m->description);
    return 1;
}

static int read_manifest(struct archive *a, struct manifest *m) {
    memset(m, 0, sizeof *m);
    return each(a, manifest_fn, m) == 1 && m->name[0] ? 0 : -1;
}

static int installed_version(const char *name, char *version, int size) {
    char path[96];
    snprintf(path, sizeof path, "%s/%s.list", DB, name);
    int fd = open(path, O_READ);
    if (fd < 0)
        return 0;
    char buf[64];
    int64_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    buf[n > 0 ? n : 0] = 0;
    int i = 0;
    while (buf[i] && buf[i] != '\n' && i < size - 1) {
        version[i] = buf[i];
        i++;
    }
    version[i] = 0;
    return 1;
}

static int cmd_list(void) {
    struct dirent d;
    printf("%-10s %-8s %-10s %s\n", "PACKAGE", "VERSION", "STATUS", "DESCRIPTION");
    for (int i = 0; readdir(REPO, i, &d) == 1; i++) {
        char path[96];
        snprintf(path, sizeof path, "%s/%s", REPO, d.name);
        struct archive a;
        struct manifest m;
        if (load(path, &a) < 0)
            continue;
        if (read_manifest(&a, &m) < 0) {
            free(a.data);
            continue;
        }
        char have[16];
        const char *status = installed_version(m.name, have, sizeof have) ? "installed" : "-";
        printf("%-10s %-8s %-10s %s\n", m.name, m.version, status, m.description);
        free(a.data);
    }
    return 0;
}

struct install_ctx {
    int list_fd;
    int count;
    int failed;
};

static void make_parents(const char *path) {
    char dir[128];
    strncpy(dir, path, sizeof dir - 1);
    dir[sizeof dir - 1] = 0;
    for (char *p = dir + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(dir);
            *p = '/';
        }
    }
}

static int install_fn(const char *name, const uint8_t *data, uint64_t size, void *ctx) {
    struct install_ctx *c = ctx;
    if (strcmp(name, "MANIFEST") == 0)
        return 0;
    char dest[128];
    snprintf(dest, sizeof dest, "%s/%s", PREFIX, name);
    make_parents(dest);
    int fd = open(dest, O_CREATE | O_TRUNC);
    if (fd < 0 || write(fd, data, size) != (int64_t)size) {
        printf("pkg: cannot write %s: %s\n", dest, strerror(errno));
        c->failed = 1;
        if (fd >= 0)
            close(fd);
        return 1;
    }
    close(fd);
    if (strncmp(name, "bin/", 4) == 0)
        chmod(dest, 0755);
    write(c->list_fd, dest, strlen(dest));
    write(c->list_fd, "\n", 1);
    printf("  %s (%lu bytes)\n", dest, size);
    c->count++;
    return 0;
}

static const char *fetch(const char *what, char *tmp) {
    if (strncmp(what, "http://", 7) != 0) {
        if (strchr(what, '/'))
            return what;
        static char path[96];
        struct dirent d;
        for (int i = 0; readdir(REPO, i, &d) == 1; i++) {
            snprintf(path, sizeof path, "%s/%s", REPO, d.name);
            struct archive a;
            struct manifest m;
            if (load(path, &a) < 0)
                continue;
            int found = read_manifest(&a, &m) == 0 && strcmp(m.name, what) == 0;
            free(a.data);
            if (found)
                return path;
        }
        return 0;
    }
    snprintf(tmp, 64, "/tmp/download.pkg");
    int fd = open(tmp, O_CREATE | O_TRUNC);
    if (fd < 0)
        return 0;
    char status[64];
    printf("Downloading %s\n", what);
    int64_t n = http_get(what, fd, status, sizeof status, 0);
    close(fd);
    if (n <= 0 || !strstr(status, " 200 ")) {
        printf("pkg: download failed: %s\n", n < 0 ? strerror(errno) : status);
        return 0;
    }
    return tmp;
}

static int cmd_install(const char *what) {
    char tmp[64];
    const char *path = fetch(what, tmp);
    struct archive a;
    struct manifest m;
    if (!path || load(path, &a) < 0) {
        printf("pkg: %s: package not found\n", what);
        return 1;
    }
    if (read_manifest(&a, &m) < 0) {
        printf("pkg: %s: not a valid package\n", what);
        free(a.data);
        return 1;
    }
    char have[16];
    int upgrade = installed_version(m.name, have, sizeof have);
    mkdir("/usr/local/share");
    mkdir(DB);
    char list[96];
    snprintf(list, sizeof list, "%s/%s.list", DB, m.name);
    struct install_ctx c = { open(list, O_CREATE | O_TRUNC), 0, 0 };
    if (c.list_fd < 0) {
        printf("pkg: cannot record %s: %s\n", list, strerror(errno));
        free(a.data);
        return 1;
    }
    write(c.list_fd, m.version, strlen(m.version));
    write(c.list_fd, "\n", 1);
    printf("%s %s %s\n", upgrade ? "Reinstalling" : "Installing", m.name, m.version);
    each(&a, install_fn, &c);
    close(c.list_fd);
    free(a.data);
    if (c.failed) {
        unlink(list);
        return 1;
    }
    printf("Installed %s %s: %d files\n", m.name, m.version, c.count);
    return 0;
}

static int cmd_remove(const char *name) {
    char list[96];
    snprintf(list, sizeof list, "%s/%s.list", DB, name);
    int fd = open(list, O_READ);
    if (fd < 0) {
        printf("pkg: %s is not installed\n", name);
        return 1;
    }
    char buf[1024];
    int64_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    buf[n > 0 ? n : 0] = 0;
    int removed = 0;
    char *line = strchr(buf, '\n');
    while (line && *++line) {
        char *end = strchr(line, '\n');
        if (end)
            *end = 0;
        if (unlink(line) == 0) {
            printf("  removed %s\n", line);
            removed++;
        }
        line = end;
    }
    unlink(list);
    printf("Removed %s: %d files\n", name, removed);
    return 0;
}

static int cmd_info(const char *name) {
    char tmp[64];
    const char *path = fetch(name, tmp);
    struct archive a;
    struct manifest m;
    if (!path || load(path, &a) < 0) {
        printf("pkg: %s: package not found\n", name);
        return 1;
    }
    int bad = read_manifest(&a, &m) < 0;
    free(a.data);
    if (bad) {
        printf("pkg: %s: not a valid package\n", name);
        return 1;
    }
    char have[16];
    printf("Name:        %s\nVersion:     %s\nDescription: %s\nInstalled:   %s\n", m.name, m.version,
           m.description, installed_version(m.name, have, sizeof have) ? have : "no");
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], "list") == 0)
        return argc < 2 ? (puts("usage: pkg list | info <name> | install <name|file|url> | remove <name>"), cmd_list()) : cmd_list();
    if (argc == 3 && strcmp(argv[1], "install") == 0)
        return cmd_install(argv[2]);
    if (argc == 3 && strcmp(argv[1], "remove") == 0)
        return cmd_remove(argv[2]);
    if (argc == 3 && strcmp(argv[1], "info") == 0)
        return cmd_info(argv[2]);
    puts("usage: pkg list | info <name> | install <name|file|url> | remove <name>");
    return 1;
}
