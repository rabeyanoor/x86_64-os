#include <libc.h>

static void name_from(const char *url, char *out, int size) {
    const char *start = url, *end;
    const char *scheme = strstr(url, "://");
    if (scheme)
        start = scheme + 3;
    end = start;
    while (*end && *end != '?' && *end != '#')
        end++;
    const char *slash = 0;
    for (const char *p = start; p < end; p++)
        if (*p == '/')
            slash = p;
    int n = 0;
    if (slash && slash + 1 < end)
        for (const char *p = slash + 1; p < end && n < size - 1; p++)
            out[n++] = *p;
    out[n] = 0;
    if (!n)
        snprintf(out, (size_t)size, "index.html");
}

int main(int argc, char **argv) {
    const char *url = 0, *file = 0;
    int quiet = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-q") == 0)
            quiet = 1;
        else if (strcmp(argv[i], "-O") == 0 && i + 1 < argc)
            file = argv[++i];
        else if (!url)
            url = argv[i];
        else if (!file)
            file = argv[i];
    }
    if (!url) {
        puts("usage: wget [-q] [-O file] URL [file]");
        puts("  downloads http:// and https:// addresses into a file");
        return 1;
    }
    char name[96];
    if (!file) {
        name_from(url, name, sizeof name);
        file = name;
    }
    int to_stdout = strcmp(file, "-") == 0;
    int out = to_stdout ? 1 : open(file, O_CREATE | O_TRUNC);
    if (out < 0) {
        printf("wget: %s: %s\n", file, strerror(errno));
        return 1;
    }
    if (!quiet && !to_stdout)
        printf("Saving to %s\n", file);
    char status[96];
    int64_t n = http_get(url, out, status, sizeof status, quiet || to_stdout ? 0 : 2);
    if (!to_stdout)
        close(out);
    if (n < 0) {
        printf("wget: %s\n", strerror(errno));
        return 1;
    }
    if (!quiet)
        printf("%s, %ld bytes received\n", status, n);
    return strstr(status, " 200 ") ? 0 : 1;
}
