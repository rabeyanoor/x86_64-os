#include <libc.h>

#define FILE_MAX 8192

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t ror(uint32_t x, int n) {
    return (x >> n) | (x << (32 - n));
}

static void block(uint32_t h[8], const uint8_t *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = k + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

void sha256(const void *data, uint64_t len, uint8_t out[32]) {
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    const uint8_t *p = data;
    uint64_t left = len;
    while (left >= 64) {
        block(h, p);
        p += 64;
        left -= 64;
    }
    uint8_t tail[128];
    memset(tail, 0, sizeof tail);
    memcpy(tail, p, left);
    tail[left] = 0x80;
    int n = left < 56 ? 64 : 128;
    uint64_t bits = len * 8;
    for (int i = 0; i < 8; i++)
        tail[n - 1 - i] = (uint8_t)(bits >> (8 * i));
    block(h, tail);
    if (n == 128)
        block(h, tail + 64);
    for (int i = 0; i < 8; i++) {
        out[4 * i] = h[i] >> 24;
        out[4 * i + 1] = h[i] >> 16;
        out[4 * i + 2] = h[i] >> 8;
        out[4 * i + 3] = h[i];
    }
}

static void to_hex(const uint8_t *in, int n, char *out) {
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < n; i++) {
        out[2 * i] = digits[in[i] >> 4];
        out[2 * i + 1] = digits[in[i] & 15];
    }
    out[2 * n] = 0;
}

static void derive(const char *salt, const char *pass, char *out) {
    uint8_t buf[32 + 32 + PASSWORD_MAX];
    uint8_t h[32];
    int sl = strlen(salt), pl = strlen(pass);
    memcpy(buf, salt, sl);
    memcpy(buf + sl, pass, pl);
    sha256(buf, sl + pl, h);
    for (int i = 0; i < 5000; i++) {
        memcpy(buf, h, 32);
        memcpy(buf + 32, salt, sl);
        memcpy(buf + 32 + sl, pass, pl);
        sha256(buf, 32 + sl + pl, h);
    }
    to_hex(h, 32, out);
}

void hash_password(const char *pass, char *out) {
    uint64_t lo, hi;
    asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    uint64_t seed[4] = { lo | hi << 32, uptime_ms(), (uint64_t)getpid(), (uint64_t)(uintptr_t)&seed };
    uint8_t r[32];
    sha256(seed, sizeof seed, r);
    char salt[17];
    to_hex(r, 8, salt);
    char digest[65];
    derive(salt, pass, digest);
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

static int write_file(const char *path, const char *buf) {
    int fd = open(path, O_WRITE | O_CREATE | O_TRUNC);
    if (fd < 0)
        return -1;
    int64_t len = strlen(buf);
    int ok = write(fd, buf, len) == len;
    close(fd);
    return ok ? 0 : -1;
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
    derive(salt, pass, digest);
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
