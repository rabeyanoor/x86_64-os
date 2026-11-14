#include <libc.h>
#include "sha256.h"

#define FILE_MAX 8192

void hash_password(const char *pass, char *out) {
    uint64_t lo, hi;
    asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    uint64_t seed[4] = { lo | hi << 32, uptime_ms(), (uint64_t)getpid(), (uint64_t)(uintptr_t)&seed };
    uint8_t r[32];
    sha256(seed, sizeof seed, r);
    char salt[17];
    sha256_hex(r, 8, salt);
    char digest[65];
    sha256_derive(salt, pass, digest);
    snprintf(out, HASH_MAX, "$5$%s$%s", salt, digest);
}

static int read_file(const char *path, char *buf, int size) {
    int fd = open(path, O_READ);
    if (fd < 0)
        return -1;
    int n = 0;
    int64_t r;
    while (n < size - 1 && (r = read(fd, buf + n, size - 1 - n)) > 0)
        n += r;
    close(fd);
    buf[n] = 0;
    return n;
}

static int write_one(const char *path, const char *buf) {
    int fd = open(path, O_WRITE | O_CREATE | O_TRUNC);
    if (fd < 0)
        return -1;
    int64_t len = strlen(buf);
    int ok = write(fd, buf, len) == len;
    close(fd);
    return ok ? 0 : -1;
}

static int write_file(const char *path, const char *buf) {
    int r = write_one(path, buf);
    struct dirent st;
    char saved[96];
    snprintf(saved, sizeof saved, "/disk/x86_64-os%s", path);
    if (r == 0 && strncmp(path, "/etc/", 5) == 0 && stat("/disk/x86_64-os/etc", &st) == 0)
        write_one(saved, buf);
    return r;
}

static int split_fields(char *line, char **f, int max) {
    int n = 0;
    f[n++] = line;
    for (char *p = line; *p && n < max; p++)
        if (*p == ':') {
            *p = 0;
            f[n++] = p + 1;
        }
    return n;
}

static char *next_line(char **cursor) {
    char *line = *cursor;
    if (!*line)
        return 0;
    char *nl = strchr(line, '\n');
    if (nl) {
        *nl = 0;
        *cursor = nl + 1;
    } else {
        *cursor = line + strlen(line);
    }
    return line;
}

static int find_user(int by_uid, const char *name, int uid, struct passwd *out) {
    static char buf[FILE_MAX];
    if (read_file("/etc/passwd", buf, sizeof buf) < 0)
        return -1;
    char *cursor = buf, *line;
    while ((line = next_line(&cursor))) {
        char *f[7];
        if (split_fields(line, f, 7) < 7)
            continue;
        if (by_uid ? atoi(f[2]) != uid : strcmp(f[0], name) != 0)
            continue;
        memset(out, 0, sizeof *out);
        strncpy(out->name, f[0], sizeof out->name - 1);
        out->uid = atoi(f[2]);
        out->gid = atoi(f[3]);
        strncpy(out->gecos, f[4], sizeof out->gecos - 1);
        strncpy(out->home, f[5], sizeof out->home - 1);
        strncpy(out->shell, f[6], sizeof out->shell - 1);
        return 0;
    }
    return -1;
}

int getpwnam(const char *name, struct passwd *out) {
    return find_user(0, name, 0, out);
}

int getpwuid(int uid, struct passwd *out) {
    return find_user(1, 0, uid, out);
}

int next_free_uid(void) {
    static char buf[FILE_MAX];
    if (read_file("/etc/passwd", buf, sizeof buf) < 0)
        return -1;
    int next = UID_USER;
    char *cursor = buf, *line;
    while ((line = next_line(&cursor))) {
        char *f[7];
        if (split_fields(line, f, 7) >= 3 && atoi(f[2]) >= next)
            next = atoi(f[2]) + 1;
    }
    return next;
}

static int shadow_entry(const char *name, char *out) {
    static char buf[FILE_MAX];
    if (read_file("/etc/shadow", buf, sizeof buf) < 0)
        return -1;
    char *cursor = buf, *line;
    while ((line = next_line(&cursor))) {
        char *f[2];
        if (split_fields(line, f, 2) == 2 && strcmp(f[0], name) == 0) {
            strncpy(out, f[1], HASH_MAX - 1);
            out[HASH_MAX - 1] = 0;
            return 0;
        }
    }
    return -1;
}

int password_state(const char *name) {
    char hash[HASH_MAX];
    if (shadow_entry(name, hash) < 0)
        return -1;
    if (hash[0] == 0)
        return PW_EMPTY;
    if (strncmp(hash, "$5$", 3) != 0)
        return PW_LOCKED;
    return PW_SET;
}

int check_password(const char *name, const char *pass) {
    char hash[HASH_MAX];
    if (shadow_entry(name, hash) < 0)
        return 0;
    if (hash[0] == 0)
        return pass[0] == 0;
    if (strncmp(hash, "$5$", 3) != 0)
        return 0;
    char *salt = hash + 3;
    char *dollar = strchr(salt, '$');
    if (!dollar)
        return 0;
    *dollar = 0;
    char digest[65];
    sha256_derive(salt, pass, digest);
    int diff = strlen(dollar + 1) != 64;
    for (int i = 0; i < 64 && dollar[1 + i]; i++)
        diff |= digest[i] ^ dollar[1 + i];
    return diff == 0;
}

static int replace_or_add(const char *path, const char *name, const char *line_out) {
    static char buf[FILE_MAX], out[FILE_MAX + 256];
    if (read_file(path, buf, sizeof buf) < 0)
        buf[0] = 0;
    out[0] = 0;
    int found = 0, len = strlen(name);
    char *cursor = buf, *line;
    while ((line = next_line(&cursor))) {
        if (!*line)
            continue;
        if (strncmp(line, name, len) == 0 && line[len] == ':') {
            found = 1;
            if (line_out)
                strcat(out, line_out), strcat(out, "\n");
        } else {
            strcat(out, line), strcat(out, "\n");
        }
    }
    if (!found && line_out)
        strcat(out, line_out), strcat(out, "\n");
    return write_file(path, out);
}

int set_password_hash(const char *name, const char *hash) {
    char line[NAME_MAX_LEN + HASH_MAX + 2];
    snprintf(line, sizeof line, "%s:%s", name, hash);
    return replace_or_add("/etc/shadow", name, line);
}

int add_user_entry(const struct passwd *pw) {
    char line[256];
    snprintf(line, sizeof line, "%s:x:%d:%d:%s:%s:%s", pw->name, pw->uid, pw->gid, pw->gecos, pw->home, pw->shell);
    return replace_or_add("/etc/passwd", pw->name, line);
}

int in_group(const char *user, const char *group) {
    static char buf[FILE_MAX];
    if (read_file("/etc/group", buf, sizeof buf) < 0)
        return 0;
    char *cursor = buf, *line;
    int len = strlen(user);
    while ((line = next_line(&cursor))) {
        char *f[4];
        if (split_fields(line, f, 4) < 4 || strcmp(f[0], group) != 0)
            continue;
        for (char *m = f[3]; *m; ) {
            if (strncmp(m, user, len) == 0 && (m[len] == ',' || m[len] == 0))
                return 1;
            char *comma = strchr(m, ',');
            if (!comma)
                break;
            m = comma + 1;
        }
    }
    return 0;
}

int add_to_group(const char *user, const char *group) {
    static char buf[FILE_MAX];
    if (in_group(user, group))
        return 0;
    if (read_file("/etc/group", buf, sizeof buf) < 0)
        return -1;
    char *cursor = buf, *line;
    while ((line = next_line(&cursor))) {
        if (strncmp(line, group, strlen(group)) != 0 || line[strlen(group)] != ':')
            continue;
        char updated[256];
        int has = line[strlen(line) - 1] != ':';
        snprintf(updated, sizeof updated, "%s%s%s", line, has ? "," : "", user);
        return replace_or_add("/etc/group", group, updated);
    }
    return -1;
}

int valid_user_name(const char *name) {
    int n = strlen(name);
    if (n == 0 || n >= NAME_MAX_LEN || !(name[0] >= 'a' && name[0] <= 'z'))
        return 0;
    for (int i = 0; i < n; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

int read_password(const char *prompt, char *buf, int size) {
    printf("%s", prompt);
    ttyecho(0);
    int64_t n = getline(buf, size);
    ttyecho(1);
    if (n < 0) {
        buf[0] = 0;
        return -1;
    }
    return (int)n;
}

const char *user_name(int uid) {
    static struct { int uid; char name[NAME_MAX_LEN]; } cache[8];
    static int used;
    for (int i = 0; i < used; i++)
        if (cache[i].uid == uid)
            return cache[i].name;
    struct passwd pw;
    if (getpwuid(uid, &pw) < 0)
        return uid == UID_ROOT ? "root" : "?";
    int slot = used < 8 ? used++ : uid & 7;
    cache[slot].uid = uid;
    strncpy(cache[slot].name, pw.name, NAME_MAX_LEN - 1);
    return cache[slot].name;
}

int start_session(const struct passwd *pw) {
    if (setuid(pw->uid) < 0)
        return -1;
    if (chdir(pw->home) < 0)
        chdir("/");
    char *argv[] = { "shell", 0 };
    execve(pw->shell[0] ? pw->shell : "/bin/shell", argv);
    return -1;
}
