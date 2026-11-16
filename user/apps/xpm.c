#include <libc.h>
#include "sha256.h"

#define REPO   "/var/pkg"
#define INDEX  "/var/pkg/INDEX"
#define PREFIX "/usr/local"
#define DB     "/usr/local/share/pkg"
#define BACKUP "/usr/local/share/pkg/rollback"

struct manifest {
    char name[32], version[16], description[96], category[24];
};

struct entry {
    char name[32], version[16], sum[65], category[24], file[48];
};

static const char *tool = "xpm";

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
    field((const char *)data, size, "category", m->category, sizeof m->category);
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

static int word(const char **p, char *out, int size) {
    while (**p == ' ')
        (*p)++;
    int n = 0;
    while (**p && **p != ' ' && **p != '\n') {
        if (n < size - 1)
            out[n++] = **p;
        (*p)++;
    }
    out[n] = 0;
    return n;
}

static int index_entry(int want, struct entry *e) {
    static char buf[4096];
    static int loaded = -1;
    if (loaded < 0) {
        int fd = open(INDEX, O_READ);
        int64_t n = fd >= 0 ? read(fd, buf, sizeof buf - 1) : 0;
        if (fd >= 0)
            close(fd);
        buf[n > 0 ? n : 0] = 0;
        loaded = 1;
    }
    const char *p = buf;
    for (int i = 0; *p; i++) {
        memset(e, 0, sizeof *e);
        word(&p, e->name, sizeof e->name);
        word(&p, e->version, sizeof e->version);
        word(&p, e->sum, sizeof e->sum);
        word(&p, e->category, sizeof e->category);
        word(&p, e->file, sizeof e->file);
        while (*p && *p != '\n')
            p++;
        if (*p)
            p++;
        if (i == want)
            return e->name[0] ? 0 : -1;
    }
    return -1;
}

static int index_find(const char *name, struct entry *e) {
    for (int i = 0; index_entry(i, e) == 0; i++)
        if (strcmp(e->name, name) == 0)
            return 0;
    return -1;
}

static void digest(const struct archive *a, char *out) {
    uint8_t sum[32];
    sha256(a->data, a->size, sum);
    sha256_hex(sum, 32, out);
}

static int lower(int c) {
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int contains(const char *hay, const char *needle) {
    for (; *hay; hay++) {
        int k = 0;
        while (needle[k] && lower(hay[k]) == lower(needle[k]))
            k++;
        if (!needle[k])
            return 1;
    }
    return !*needle;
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
        printf("%s: cannot write %s: %s\n", tool, dest, strerror(errno));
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
        printf("%s: download failed: %s\n", tool, n < 0 ? strerror(errno) : status);
        return 0;
    }
    return tmp;
}

static int copy_file(const char *from, const char *to) {
    int in = open(from, O_READ);
    if (in < 0)
        return -1;
    int out = open(to, O_CREATE | O_TRUNC);
    if (out < 0) {
        close(in);
        return -1;
    }
    char buf[1024];
    int64_t n;
    int bad = 0;
    while ((n = read(in, buf, sizeof buf)) > 0)
        bad |= write(out, buf, n) != n;
    close(in);
    close(out);
    return bad || n < 0 ? -1 : 0;
}

static int read_list(const char *path, char *buf, int size) {
    int fd = open(path, O_READ);
    if (fd < 0)
        return -1;
    int64_t n = read(fd, buf, size - 1);
    close(fd);
    buf[n > 0 ? n : 0] = 0;
    return 0;
}

static int backup(const char *name) {
    char list[96], buf[1024], dir[96], copy[128];
    snprintf(list, sizeof list, "%s/%s.list", DB, name);
    if (read_list(list, buf, sizeof buf))
        return 0;
    mkdir(BACKUP);
    snprintf(dir, sizeof dir, "%s/%s", BACKUP, name);
    mkdir(dir);
    int i = 0;
    char *line = strchr(buf, '\n');
    while (line && *++line) {
        char *end = strchr(line, '\n');
        if (end)
            *end = 0;
        snprintf(copy, sizeof copy, "%s/%d", dir, i++);
        if (copy_file(line, copy))
            return -1;
        line = end;
    }
    snprintf(copy, sizeof copy, "%s/%s.list", BACKUP, name);
    return copy_file(list, copy);
}

static int cmd_rollback(const char *name) {
    char saved[96], buf[1024], copy[128];
    snprintf(saved, sizeof saved, "%s/%s.list", BACKUP, name);
    if (read_list(saved, buf, sizeof buf)) {
        printf("%s: no earlier version of %s is kept\n", tool, name);
        return 1;
    }
    char version[16];
    int k = 0;
    while (buf[k] && buf[k] != '\n' && k < 15) {
        version[k] = buf[k];
        k++;
    }
    version[k] = 0;
    int i = 0, bad = 0;
    char *line = strchr(buf, '\n');
    while (line && *++line) {
        char *end = strchr(line, '\n');
        if (end)
            *end = 0;
        snprintf(copy, sizeof copy, "%s/%s/%d", BACKUP, name, i++);
        if (copy_file(copy, line)) {
            printf("  cannot restore %s\n", line);
            bad = 1;
        } else {
            if (strstr(line, "/bin/"))
                chmod(line, 0755);
            printf("  restored %s\n", line);
            unlink(copy);
        }
        line = end;
    }
    char list[96];
    snprintf(list, sizeof list, "%s/%s.list", DB, name);
    if (!bad && copy_file(saved, list) == 0) {
        unlink(saved);
        printf("Rolled back %s to %s\n", name, version);
        return 0;
    }
    printf("%s: rollback of %s failed\n", tool, name);
    return 1;
}

static int cmd_rollback_all(void) {
    struct dirent d;
    int any = 0, bad = 0;
    for (int i = 0; readdir(BACKUP, i, &d) == 1; i++) {
        int len = (int)strlen(d.name);
        if (len > 5 && strcmp(d.name + len - 5, ".list") == 0) {
            d.name[len - 5] = 0;
            any = 1;
            if (cmd_rollback(d.name))
                bad = 1;
            else
                i = -1;
        }
    }
    if (!any)
        puts("Nothing to roll back.");
    return bad;
}

static int cmd_install(const char *what) {
    char tmp[64];
    const char *path = fetch(what, tmp);
    struct archive a;
    struct manifest m;
    if (!path || load(path, &a) < 0) {
        printf("%s: %s: package not found\n", tool, what);
        return 1;
    }
    if (read_manifest(&a, &m) < 0) {
        printf("%s: %s: not a valid package\n", tool, what);
        free(a.data);
        return 1;
    }
    struct entry e;
    char sum[65];
    digest(&a, sum);
    if (index_find(m.name, &e) == 0 && strcmp(e.version, m.version) == 0) {
        if (strcmp(e.sum, sum) != 0) {
            printf("%s: %s %s: SHA-256 does not match the repository index; not installed\n", tool, m.name, m.version);
            free(a.data);
            return 1;
        }
        char brief[17];
        memcpy(brief, sum, 16);
        brief[16] = 0;
        printf("Verified %s %s (sha256 %s...)\n", m.name, m.version, brief);
    } else {
        printf("warning: %s %s is not in the repository index; it cannot be verified\n", m.name, m.version);
    }
    char have[16];
    int upgrade = installed_version(m.name, have, sizeof have);
    if (upgrade && strcmp(have, m.version) != 0) {
        if (backup(m.name)) {
            printf("%s: cannot keep a copy of %s %s; not upgrading\n", tool, m.name, have);
            free(a.data);
            return 1;
        }
        printf("Kept %s %s for rollback\n", m.name, have);
    }
    mkdir("/usr/local/share");
    mkdir(DB);
    char list[96];
    snprintf(list, sizeof list, "%s/%s.list", DB, m.name);
    struct install_ctx c = { open(list, O_CREATE | O_TRUNC), 0, 0 };
    if (c.list_fd < 0) {
        printf("%s: cannot record %s: %s\n", tool, list, strerror(errno));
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
        printf("%s: %s is not installed\n", tool, name);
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
        printf("%s: %s: package not found\n", tool, name);
        return 1;
    }
    int bad = read_manifest(&a, &m) < 0;
    char sum[65];
    digest(&a, sum);
    free(a.data);
    if (bad) {
        printf("%s: %s: not a valid package\n", tool, name);
        return 1;
    }
    char have[16];
    printf("Name:        %s\nVersion:     %s\nCategory:    %s\nDescription: %s\nInstalled:   %s\nSHA-256:     %s\n",
           m.name, m.version, m.category[0] ? m.category : "-", m.description,
           installed_version(m.name, have, sizeof have) ? have : "no", sum);
    return 0;
}

static int cmd_search(const char *what) {
    struct dirent d;
    int found = 0;
    for (int i = 0; readdir(REPO, i, &d) == 1; i++) {
        char path[96];
        snprintf(path, sizeof path, "%s/%s", REPO, d.name);
        struct archive a;
        struct manifest m;
        if (load(path, &a) < 0)
            continue;
        int ok = read_manifest(&a, &m) == 0;
        free(a.data);
        if (!ok || (!contains(m.name, what) && !contains(m.description, what) && !contains(m.category, what)))
            continue;
        found++;
        printf("%d. %-10s %-6s %s\n", found, m.name, m.version, m.description);
    }
    if (!found)
        printf("No packages match '%s'.\n", what);
    return 0;
}

static int updates(int install) {
    struct entry e;
    int count = 0, failed = 0;
    for (int i = 0; index_entry(i, &e) == 0; i++) {
        char have[16];
        if (!installed_version(e.name, have, sizeof have) || strcmp(have, e.version) == 0)
            continue;
        count++;
        printf("%s %s -> %s\n", e.name, have, e.version);
        if (install)
            failed |= cmd_install(e.name);
    }
    if (!count)
        puts("All installed packages are up to date.");
    else if (!install)
        printf("%d update%s available. Run xpm upgrade to install.\n", count, count == 1 ? "" : "s");
    return failed;
}

static int verify_one(const char *name) {
    char list[96];
    snprintf(list, sizeof list, "%s/%s.list", DB, name);
    int fd = open(list, O_READ);
    if (fd < 0) {
        printf("%s: %s is not installed\n", tool, name);
        return 1;
    }
    char buf[1024];
    int64_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    buf[n > 0 ? n : 0] = 0;
    int files = 0, missing = 0;
    char *line = strchr(buf, '\n');
    while (line && *++line) {
        char *end = strchr(line, '\n');
        if (end)
            *end = 0;
        struct dirent st;
        files++;
        if (stat(line, &st) < 0) {
            printf("  missing %s\n", line);
            missing++;
        }
        line = end;
    }
    struct entry e;
    const char *repo = "not in the index";
    char path[96], sum[65];
    if (index_find(name, &e) == 0) {
        snprintf(path, sizeof path, "%s/%s", REPO, e.file);
        struct archive a;
        if (load(path, &a) == 0) {
            digest(&a, sum);
            free(a.data);
            repo = strcmp(sum, e.sum) == 0 ? "repository copy verified" : "repository copy is corrupt";
        }
    }
    printf("%s: %d files, %d missing, %s\n", name, files, missing, repo);
    return missing != 0;
}

static int cmd_verify(const char *name) {
    if (name)
        return verify_one(name);
    struct dirent d;
    int bad = 0, any = 0;
    for (int i = 0; readdir(DB, i, &d) == 1; i++) {
        int len = (int)strlen(d.name);
        if (len > 5 && strcmp(d.name + len - 5, ".list") == 0) {
            d.name[len - 5] = 0;
            bad |= verify_one(d.name);
            any = 1;
        }
    }
    if (!any)
        puts("No packages are installed.");
    return bad;
}

static int usage(void) {
    printf("usage: %s list | search <word> | info <name> | install <name|file|url> | remove <name>\n", tool);
    printf("       %s update | upgrade | verify [name] | rollback [name]\n", tool);
    return 1;
}

int main(int argc, char **argv) {
    const char *base = argv[0];
    for (const char *p = argv[0]; *p; p++)
        if (*p == '/')
            base = p + 1;
    if (strcmp(base, "pkg") == 0)
        tool = "pkg";
    if (argc < 2)
        return usage(), cmd_list();
    const char *cmd = argv[1], *arg = argc > 2 ? argv[2] : 0;
    if (strcmp(cmd, "list") == 0)
        return cmd_list();
    if (strcmp(cmd, "update") == 0)
        return updates(0);
    if (strcmp(cmd, "upgrade") == 0)
        return updates(1);
    if (strcmp(cmd, "verify") == 0)
        return cmd_verify(arg);
    if (strcmp(cmd, "rollback") == 0)
        return arg ? cmd_rollback(arg) : cmd_rollback_all();
    if (!arg)
        return usage();
    if (strcmp(cmd, "install") == 0)
        return cmd_install(arg);
    if (strcmp(cmd, "remove") == 0)
        return cmd_remove(arg);
    if (strcmp(cmd, "info") == 0)
        return cmd_info(arg);
    if (strcmp(cmd, "search") == 0)
        return cmd_search(arg);
    return usage();
}
