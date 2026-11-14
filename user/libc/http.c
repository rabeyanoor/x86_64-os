#include "libc.h"

static int parse_url(const char *url, char *host, int *port, char *path) {
    if (strncmp(url, "http://", 7) == 0)
        url += 7;
    int n = 0;
    while (*url && *url != '/' && *url != ':' && n < 63)
        host[n++] = *url++;
    host[n] = 0;
    *port = 80;
    if (*url == ':')
        *port = (int)strtol(url + 1, (char **)&url, 10);
    strncpy(path, *url ? url : "/", 127);
    path[127] = 0;
    return host[0] ? 0 : -1;
}

int64_t http_get(const char *url, int out_fd, char *status, int status_size, int verbose) {
    char host[64], path[128];
    int port;
    if (parse_url(url, host, &port, path) < 0) {
        errno = EINVAL;
        return -1;
    }
    uint32_t ip;
    if (resolve(host, &ip) < 0)
        return -1;
    if (verbose) {
        char addr[16];
        format_ip(ip, addr);
        printf("Connecting to %s (%s):%d... ", host, addr, port);
    }
    int s = socket(SOCK_TCP);
    if (s < 0 || connect(s, ip, port) < 0) {
        int e = errno;
        if (s >= 0)
            sockclose(s);
        if (verbose)
            printf("failed: %s\n", strerror(e));
        errno = e;
        return -1;
    }
    if (verbose)
        puts("connected.");
    char req[256];
    int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: x86_64-os\r\n\r\n", path, host);
    if (send(s, req, n) != n) {
        sockclose(s);
        return -1;
    }
    char buf[1024];
    int64_t got, total = 0;
    int in_body = 0, line_done = 0, e = 0, si = 0;
    static const char end[] = "\r\n\r\n";
    if (status_size)
        status[0] = 0;
    while ((got = recv(s, buf, sizeof buf, 5000)) > 0) {
        for (int64_t i = 0; i < got; i++) {
            char c = buf[i];
            if (in_body) {
                total++;
                write(out_fd, &c, 1);
                continue;
            }
            if (!line_done && c != '\r' && c != '\n' && si < status_size - 1) {
                status[si++] = c;
                status[si] = 0;
            }
            if (c == '\n')
                line_done = 1;
            e = c == end[e] ? e + 1 : (c == '\r' ? 1 : 0);
            if (e == 4)
                in_body = 1;
        }
    }
    sockclose(s);
    if (!in_body) {
        errno = EIO;
        return -1;
    }
    return total;
}
