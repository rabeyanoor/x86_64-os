#include "libc.h"
#include "tls.h"

#define MAX_REDIRECTS 5

struct url {
    int https;
    char host[128];
    int port;
    char path[512];
};

struct conn {
    int sock;
    struct tls *tls;
};

static int lower(int c) {
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int same_word(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++)
        if (lower(a[i]) != lower(b[i]) || !b[i])
            return 0;
    return 1;
}

static int parse_url(const char *text, struct url *u) {
    memset(u, 0, sizeof *u);
    u->port = 80;
    if (same_word(text, "https://", 8)) {
        u->https = 1;
        u->port = 443;
        text += 8;
    } else if (same_word(text, "http://", 7)) {
        text += 7;
    }
    int n = 0;
    while (*text && *text != '/' && *text != ':' && *text != '?' && n < (int)sizeof u->host - 1)
        u->host[n++] = *text++;
    u->host[n] = 0;
    if (*text == ':')
        u->port = (int)strtol(text + 1, (char **)&text, 10);
    if (*text == '?')
        snprintf(u->path, sizeof u->path, "/%s", text);
    else
        snprintf(u->path, sizeof u->path, "%s", *text ? text : "/");
    return u->host[0] && u->port > 0 && u->port < 65536 ? 0 : -1;
}

static int64_t conn_send(struct conn *c, const void *buf, uint64_t len) {
    return c->tls ? tls_send(c->tls, buf, len) : send(c->sock, buf, len);
}

static int64_t conn_recv(struct conn *c, void *buf, uint64_t len) {
    return c->tls ? tls_recv(c->tls, buf, len, 15000) : recv(c->sock, buf, len, 15000);
}

static void conn_close(struct conn *c) {
    if (c->tls)
        tls_close(c->tls);
    if (c->sock >= 0)
        sockclose(c->sock);
    c->tls = 0;
    c->sock = -1;
}

struct reader_state {
    struct conn *c;
    char buf[4096];
    int len, pos, eof;
};

static int fill(struct reader_state *r) {
    if (r->eof)
        return 0;
    int64_t n = conn_recv(r->c, r->buf, sizeof r->buf);
    if (n <= 0) {
        r->eof = 1;
        return 0;
    }
    r->len = (int)n;
    r->pos = 0;
    return 1;
}

static int next_byte(struct reader_state *r) {
    if (r->pos >= r->len && !fill(r))
        return -1;
    return (unsigned char)r->buf[r->pos++];
}

static int read_line_from(struct reader_state *r, char *line, int size) {
    int n = 0, c;
    while ((c = next_byte(r)) >= 0) {
        if (c == '\n')
            break;
        if (c != '\r' && n < size - 1)
            line[n++] = (char)c;
    }
    line[n] = 0;
    return c < 0 && n == 0 ? -1 : n;
}

static void human(uint64_t bytes, char *out, int size) {
    if (bytes >= 10ULL * 1024 * 1024)
        snprintf(out, (size_t)size, "%lu MB", bytes / (1024 * 1024));
    else if (bytes >= 10 * 1024)
        snprintf(out, (size_t)size, "%lu KB", bytes / 1024);
    else
        snprintf(out, (size_t)size, "%lu B", bytes);
}

static void progress(uint64_t done, int64_t total, uint64_t started, int final) {
    char have[24], rate[24];
    uint64_t ms = uptime_ms() - started;
    human(done, have, sizeof have);
    human(ms ? done * 1000 / ms : done, rate, sizeof rate);
    if (total > 0) {
        int pct = (int)(done * 100 / (uint64_t)total);
        char bar[26];
        int fillw = pct / 4;
        for (int i = 0; i < 25; i++)
            bar[i] = i < fillw ? '=' : i == fillw ? '>' : ' ';
        bar[25] = 0;
        printf("\r%3d%% [%s] %s  %s/s   ", pct, bar, have, rate);
    } else {
        printf("\r%s  %s/s   ", have, rate);
    }
    if (final)
        printf("\n");
}

static int write_out(int fd, const char *buf, uint64_t n) {
    while (n) {
        int64_t w = write(fd, buf, n);
        if (w <= 0)
            return -1;
        buf += w;
        n -= (uint64_t)w;
    }
    return 0;
}

static int connect_url(const struct url *u, struct conn *c, int verbose) {
    c->sock = -1;
    c->tls = 0;
    uint32_t ip;
    if (resolve(u->host, &ip) < 0) {
        if (verbose)
            printf("Cannot find the address of %s\n", u->host);
        errno = ENOENT;
        return -1;
    }
    if (verbose) {
        char addr[16];
        format_ip(ip, addr);
        printf("Connecting to %s (%s):%d... ", u->host, addr, u->port);
    }
    c->sock = socket(SOCK_TCP);
    if (c->sock < 0 || connect(c->sock, ip, u->port) < 0) {
        int e = errno;
        conn_close(c);
        if (verbose)
            printf("failed: %s\n", strerror(e));
        errno = e;
        return -1;
    }
    if (u->https) {
        char why[80];
        c->tls = tls_connect(c->sock, u->host, why, sizeof why);
        if (!c->tls) {
            if (verbose)
                printf("secure connection failed: %s\n", why);
            conn_close(c);
            errno = EIO;
            return -1;
        }
    }
    if (verbose)
        printf(u->https ? "connected (TLS 1.3).\n" : "connected.\n");
    return 0;
}

static void resolve_location(struct url *u, const char *location) {
    if (same_word(location, "http://", 7) || same_word(location, "https://", 8)) {
        parse_url(location, u);
    } else if (location[0] == '/') {
        snprintf(u->path, sizeof u->path, "%s", location);
    } else {
        char base[512];
        snprintf(base, sizeof base, "%s", u->path);
        char *slash = 0;
        for (char *p = base; *p; p++)
            if (*p == '/')
                slash = p;
        if (slash)
            slash[1] = 0;
        snprintf(u->path, sizeof u->path, "%s%s", base, location);
    }
}

static int64_t body(struct reader_state *r, int out_fd, int64_t length, int chunked, int verbose) {
    uint64_t total = 0, started = uptime_ms(), shown = 0;
    if (chunked) {
        char line[64];
        for (;;) {
            if (read_line_from(r, line, sizeof line) < 0)
                return -1;
            int64_t size = strtol(line, 0, 16);
            if (size <= 0)
                break;
            while (size > 0) {
                if (r->pos >= r->len && !fill(r))
                    return -1;
                int n = r->len - r->pos < size ? r->len - r->pos : (int)size;
                if (write_out(out_fd, r->buf + r->pos, (uint64_t)n))
                    return -1;
                r->pos += n;
                size -= n;
                total += (uint64_t)n;
            }
            read_line_from(r, line, sizeof line);
            if (verbose > 1 && uptime_ms() - shown > 300) {
                progress(total, -1, started, 0);
                shown = uptime_ms();
            }
        }
    } else {
        while (length < 0 || (int64_t)total < length) {
            if (r->pos >= r->len && !fill(r))
                break;
            int n = r->len - r->pos;
            if (length >= 0 && (int64_t)n > length - (int64_t)total)
                n = (int)(length - (int64_t)total);
            if (write_out(out_fd, r->buf + r->pos, (uint64_t)n))
                return -1;
            r->pos += n;
            total += (uint64_t)n;
            if (verbose > 1 && uptime_ms() - shown > 300) {
                progress(total, length, started, 0);
                shown = uptime_ms();
            }
        }
        if (length >= 0 && (int64_t)total < length) {
            errno = EIO;
            return -1;
        }
    }
    if (verbose > 1)
        progress(total, length, started, 1);
    return (int64_t)total;
}

int64_t http_get(const char *address, int out_fd, char *status, int status_size, int verbose) {
    struct url u;
    if (parse_url(address, &u) < 0) {
        errno = EINVAL;
        return -1;
    }
    if (status_size)
        status[0] = 0;
    for (int hop = 0; hop <= MAX_REDIRECTS; hop++) {
        struct conn c;
        if (connect_url(&u, &c, verbose))
            return -1;
        char req[800], host[160];
        if ((u.https && u.port == 443) || (!u.https && u.port == 80))
            snprintf(host, sizeof host, "%s", u.host);
        else
            snprintf(host, sizeof host, "%s:%d", u.host, u.port);
        int n = snprintf(req, sizeof req,
                         "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: x86_64-os-wget/1.14\r\nAccept: */*\r\n"
                         "Accept-Encoding: identity\r\nConnection: close\r\n\r\n",
                         u.path, host);
        if (conn_send(&c, req, (uint64_t)n) != n) {
            conn_close(&c);
            errno = EIO;
            return -1;
        }
        struct reader_state *r = malloc(sizeof *r);
        if (!r) {
            conn_close(&c);
            errno = ENOMEM;
            return -1;
        }
        memset(r, 0, sizeof *r);
        r->c = &c;
        char line[512], location[512] = "";
        int64_t length = -1;
        int chunked = 0, code = 0;
        if (read_line_from(r, line, sizeof line) <= 0) {
            free(r);
            conn_close(&c);
            errno = EIO;
            return -1;
        }
        if (status_size)
            snprintf(status, (size_t)status_size, "%s", line);
        const char *sp = strchr(line, ' ');
        code = sp ? atoi(sp + 1) : 0;
        if (verbose)
            printf("%s\n", line);
        while (read_line_from(r, line, sizeof line) > 0) {
            if (same_word(line, "content-length:", 15))
                length = strtol(line + 15 + (line[15] == ' '), 0, 10);
            else if (same_word(line, "transfer-encoding:", 18) && strstr(line, "chunked"))
                chunked = 1;
            else if (same_word(line, "location:", 9))
                snprintf(location, sizeof location, "%s", line + 9 + (line[9] == ' '));
        }
        if (code >= 300 && code < 400 && location[0] && hop < MAX_REDIRECTS) {
            free(r);
            conn_close(&c);
            if (verbose)
                printf("Redirected to %s\n", location);
            resolve_location(&u, location);
            continue;
        }
        int64_t got = body(r, out_fd, length, chunked, verbose);
        free(r);
        conn_close(&c);
        return got;
    }
    errno = EIO;
    return -1;
}
