#include <fs/tarfs.h>
#include <lib/string.h>
#include <mm/heap.h>

#define MAX_ENTRIES 256

static struct tar_entry *entries;
static int count;

static uint64_t octal(const char *s, int len) {
    uint64_t v = 0;
    for (int i = 0; i < len && s[i] >= '0' && s[i] <= '7'; i++)
        v = v * 8 + (s[i] - '0');
    return v;
}

static void normalize(char *out, const char *in, uint64_t max) {
    while (*in == '.' && in[1] == '/')
        in += 2;
    while (*in == '/')
        in++;
    strncpy(out, in, max - 1);
    out[max - 1] = 0;
    uint64_t n = strlen(out);
    while (n > 0 && out[n - 1] == '/')
        out[--n] = 0;
}

int tarfs_load(const void *archive, uint64_t size) {
    entries = kzalloc(sizeof(struct tar_entry) * MAX_ENTRIES);
    const uint8_t *p = archive;
    const uint8_t *end = p + size;
    while (p + 512 <= end && p[0] && count < MAX_ENTRIES) {
        const char *h = (const char *)p;
        if (memcmp(h + 257, "ustar", 5) != 0)
            break;
        uint64_t fsize = octal(h + 124, 12);
        char type = h[156];
        char name[256] = {0};
        if (h[345]) {
            strncpy(name, h + 345, 155);
            strcpy(name + strlen(name), "/");
        }
        strncpy(name + strlen(name), h, 100);

        struct tar_entry *e = &entries[count];
        normalize(e->path, name, sizeof e->path);
        e->data = p + 512;
        e->size = fsize;
        e->type = type == '5' ? DT_DIR : DT_FILE;
        if (e->path[0] && (type == '0' || type == 0 || type == '5'))
            count++;
        p += 512 + ((fsize + 511) & ~511ULL);
    }
    return count;
}

const struct tar_entry *tarfs_find(const char *path) {
    char want[100];
    normalize(want, path, sizeof want);
    for (int i = 0; i < count; i++)
        if (strcmp(entries[i].path, want) == 0)
            return &entries[i];
    return 0;
}

int tarfs_list(const char *dir, uint64_t index, struct dirent *out) {
    char want[100];
    normalize(want, dir, sizeof want);
    uint64_t wlen = strlen(want);
    if (wlen) {
        const struct tar_entry *d = tarfs_find(want);
        if (!d || d->type != DT_DIR)
            return -1;
    }
    uint64_t seen = 0;
    for (int i = 0; i < count; i++) {
        const char *p = entries[i].path;
        if (wlen) {
            if (strncmp(p, want, wlen) != 0 || p[wlen] != '/')
                continue;
            p += wlen + 1;
        }
        int nested = 0;
        for (const char *c = p; *c; c++)
            if (*c == '/')
                nested = 1;
        if (nested || !*p)
            continue;
        if (seen++ == index) {
            strncpy(out->name, p, sizeof out->name - 1);
            out->name[sizeof out->name - 1] = 0;
            out->size = entries[i].size;
            out->type = entries[i].type;
            return 1;
        }
    }
    return 0;
}
