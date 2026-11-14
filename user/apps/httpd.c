#include <libc.h>

static const char *root = "/var/www";

static const char *content_type(const char *path) {
    const char *dot = 0;
    for (const char *p = path; *p; p++)
        if (*p == '.')
            dot = p;
    if (dot && strcmp(dot, ".html") == 0)
        return "text/html";
    if (dot && strcmp(dot, ".css") == 0)
        return "text/css";
    return "text/plain";
}

static void send_all(int c, const char *data, int64_t n) {
    while (n > 0) {
        int64_t sent = send(c, data, n);
        if (sent <= 0)
            return;
        data += sent;
        n -= sent;
    }
}

static void reply(int c, int code, const char *status, const char *type, const char *body, int64_t len) {
    char head[256];
    int n = snprintf(head, sizeof head,
                     "HTTP/1.0 %d %s\r\nServer: x86_64-os-httpd\r\nContent-Type: %s\r\nContent-Length: %ld\r\nConnection: close\r\n\r\n",
                     code, status, type, len);
    send_all(c, head, n);
    send_all(c, body, len);
}

static int serve_file(int c, const char *path) {
    struct dirent st;
    if (stat(path, &st) < 0 || st.type != DT_FILE)
        return -1;
    int fd = open(path, O_READ);
    char *body = malloc(st.size + 1);
    if (fd < 0 || !body) {
        if (fd >= 0)
            close(fd);
        free(body);
        return -1;
    }
    int64_t n = read(fd, body, st.size);
    close(fd);
    reply(c, 200, "OK", content_type(path), body, n > 0 ? n : 0);
    free(body);
    return 0;
}

static int serve_dir(int c, const char *path, const char *url) {
    char *body = malloc(4096);
    if (!body)
        return -1;
    int n = snprintf(body, 4096, "<html><body><h1>Index of %s</h1><ul>", url);
    struct dirent d;
    for (int i = 0; readdir(path, i, &d) == 1 && n < 3800; i++)
        n += snprintf(body + n, 4096 - n, "<li><a href=\"%s%s%s\">%s%s</a></li>", url,
                      url[strlen(url) - 1] == '/' ? "" : "/", d.name, d.name, d.type == DT_DIR ? "/" : "");
    n += snprintf(body + n, 4096 - n, "</ul></body></html>");
    reply(c, 200, "OK", "text/html", body, n);
    free(body);
    return 0;
}

static int handle(int c, uint32_t ip) {
    char req[1024];
    int got = 0;
    while (got < (int)sizeof req - 1) {
        int64_t n = recv(c, req + got, sizeof req - 1 - got, 3000);
        if (n <= 0)
            break;
        got += (int)n;
        req[got] = 0;
        if (strstr(req, "\r\n\r\n"))
            break;
    }
    req[got] = 0;
    char url[128] = "";
    int code = 400;
    if (strncmp(req, "GET ", 4) == 0) {
        int i = 0;
        for (const char *p = req + 4; *p && *p != ' ' && i < (int)sizeof url - 1; p++)
            url[i++] = *p;
        url[i] = 0;
        char path[256];
        if (url[0] != '/' || strstr(url, "..")) {
            reply(c, 403, "Forbidden", "text/plain", "forbidden\n", 10);
            code = 403;
        } else {
            snprintf(path, sizeof path, "%s%s", root, url);
            struct dirent st;
            code = 200;
            if (stat(path, &st) == 0 && st.type == DT_DIR) {
                char index[300];
                snprintf(index, sizeof index, "%s%sindex.html", path, path[strlen(path) - 1] == '/' ? "" : "/");
                if (serve_file(c, index) < 0)
                    serve_dir(c, path, url);
            } else if (serve_file(c, path) < 0) {
                reply(c, 404, "Not Found", "text/plain", "not found\n", 10);
                code = 404;
            }
        }
    } else {
        reply(c, 400, "Bad Request", "text/plain", "bad request\n", 12);
    }
    char addr[16];
    format_ip(ip, addr);
    printf("httpd: %s GET %s %d\n", addr, url[0] ? url : "?", code);
    return code;
}

int main(int argc, char **argv) {
    int port = 80, limit = -1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-n") == 0 && i + 1 < argc)
            limit = atoi(argv[++i]);
        else if (argv[i][0] == '/')
            root = argv[i];
        else
            port = atoi(argv[i]);
    }
    int s = socket(SOCK_TCP);
    if (s < 0 || listen(s, port) < 0) {
        printf("httpd: cannot listen on port %d: %s\n", port, strerror(errno));
        return 1;
    }
    printf("httpd: serving %s on port %d\n", root, port);
    for (int served = 0; limit < 0 || served < limit;) {
        uint32_t ip;
        int c = accept(s, 60000, &ip);
        if (c < 0)
            continue;
        handle(c, ip);
        sockclose(c);
        served++;
    }
    sockclose(s);
    return 0;
}
