#include <libc.h>

static int parse_url(const char *url, char *host, int *port, char *path) {
    if (strncmp(url, "http://", 7) == 0)
        url += 7;
    int n = 0;
    while (*url && *url != '/' && *url != ':' && n < 63)
        host[n++] = *url++;
    host[n] = 0;
    *port = 80;
    if (*url == ':') {
        *port = (int)strtol(url + 1, (char **)&url, 10);
    }
    strcpy(path, *url ? url : "/");
    return host[0] ? 0 : -1;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: wget http://host[:port]/path [output file]");
        return 1;
    }
    char host[64], path[128];
    int port;
    if (parse_url(argv[1], host, &port, path) < 0) {
        puts("wget: bad URL");
        return 1;
    }
    uint32_t ip;
    if (resolve(host, &ip) < 0) {
        printf("wget: %s: %s\n", host, strerror(errno));
        return 1;
    }
    char addr[16];
    format_ip(ip, addr);
    printf("Connecting to %s (%s):%d... ", host, addr, port);
    int s = socket(SOCK_TCP);
    if (s < 0 || connect(s, ip, port) < 0) {
        printf("failed: %s\n", strerror(errno));
        return 1;
    }
    puts("connected.");
    char req[256];
    int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: MiniOS-wget\r\n\r\n", path, host);
    if (send(s, req, n) != n) {
        printf("wget: send failed: %s\n", strerror(errno));
        sockclose(s);
        return 1;
    }
    int out = -1;
    if (argc > 2 && (out = open(argv[2], O_CREATE | O_TRUNC)) < 0) {
        printf("wget: %s: %s\n", argv[2], strerror(errno));
        sockclose(s);
        return 1;
    }
    char buf[1024];
    int64_t got, total = 0;
    int in_body = 0, matched = 0;
    char status[64] = "";
    int si = 0;
    while ((got = recv(s, buf, sizeof buf, 5000)) > 0) {
        for (int64_t i = 0; i < got; i++) {
            char c = buf[i];
            if (!in_body) {
                if (si < 63 && c != '\r' && c != '\n' && !status[63]) {
                    if (!matched)
                        status[si++] = c;
                }
                if (c == '\n')
                    matched = 1;
                static const char end[] = "\r\n\r\n";
                static int e;
                e = c == end[e] ? e + 1 : (c == '\r' ? 1 : 0);
                if (e == 4)
                    in_body = 1;
                continue;
            }
            total++;
            if (out >= 0)
                write(out, &c, 1);
            else
                write(1, &c, 1);
        }
    }
    sockclose(s);
    if (out >= 0)
        close(out);
    printf("\n%s, %ld bytes received\n", status, total);
    return in_body ? 0 : 1;
}
