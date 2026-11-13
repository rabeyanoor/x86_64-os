#include <net/net.h>
#include <fs/vfs.h>
#include <arch/io.h>
#include <lib/string.h>

#define SOCKETS 32

struct socket {
    int used, type;
    int handle;
    uint32_t ip;
    uint16_t port;
    int connected;
    int listening;
};

static struct socket socks[SOCKETS];

static int64_t sock_read(struct file *f, void *buf, uint64_t n) {
    return socket_recv(f, buf, n, -1);
}

static int64_t sock_write(struct file *f, const void *buf, uint64_t n) {
    return socket_send(f, buf, n);
}

static void sock_close(struct file *f) {
    struct socket *k = f->priv;
    if (k->type == SOCK_TCP && k->listening)
        tcp_unlisten(k->handle);
    else if (k->type == SOCK_TCP && k->handle >= 0)
        tcp_close(k->handle);
    if (k->type == SOCK_UDP)
        udp_close(k->handle);
    k->used = 0;
}

static int sock_poll(struct file *f) {
    struct socket *k = f->priv;
    if (k->type == SOCK_UDP)
        return udp_poll(k->handle);
    if (k->listening)
        return tcp_listener_poll(k->handle);
    if (!k->connected)
        return 0;
    return tcp_poll(k->handle);
}

static const struct file_ops socket_ops = { sock_read, sock_write, sock_close, 0, sock_poll };

int socket_check(struct file *f) {
    return f && f->ops == &socket_ops;
}

static struct socket *alloc(int type) {
    uint64_t flags = irq_save();
    struct socket *k = 0;
    for (int i = 0; i < SOCKETS; i++) {
        if (!socks[i].used) {
            k = &socks[i];
            memset(k, 0, sizeof *k);
            k->used = 1;
            k->type = type;
            k->handle = -1;
            break;
        }
    }
    irq_restore(flags);
    return k;
}

static int wrap(struct socket *k, struct file **out) {
    struct file *f = file_alloc();
    if (!f)
        return -ENOMEM;
    f->ops = &socket_ops;
    f->priv = k;
    f->readable = f->writable = 1;
    *out = f;
    return 0;
}

int socket_open(int type, struct file **out) {
    if (type != SOCK_UDP && type != SOCK_TCP)
        return -EINVAL;
    struct socket *k = alloc(type);
    if (!k)
        return -ENOMEM;
    if (type == SOCK_UDP) {
        k->handle = udp_open(0);
        if (k->handle < 0) {
            k->used = 0;
            return -ENOMEM;
        }
    }
    int r = wrap(k, out);
    if (r) {
        if (type == SOCK_UDP)
            udp_close(k->handle);
        k->used = 0;
    }
    return r;
}

int socket_connect(struct file *f, uint32_t ip, uint16_t port) {
    struct socket *k = f->priv;
    if (k->connected || k->listening)
        return -EINVAL;
    k->ip = ip;
    k->port = port;
    if (k->type == SOCK_TCP) {
        int c = tcp_connect(ip, port, 5000);
        if (c < 0)
            return c;
        k->handle = c;
    }
    k->connected = 1;
    return 0;
}

int64_t socket_send(struct file *f, const void *buf, uint64_t len) {
    struct socket *k = f->priv;
    if (!k->connected)
        return -ENOTCONN;
    if (k->type == SOCK_TCP)
        return tcp_send(k->handle, buf, len);
    return udp_send(udp_port(k->handle), k->ip, k->port, buf, len);
}

int64_t socket_recv(struct file *f, void *buf, uint64_t len, int timeout_ms) {
    struct socket *k = f->priv;
    if (k->type == SOCK_TCP)
        return k->connected ? tcp_recv(k->handle, buf, len, timeout_ms) : -ENOTCONN;
    return udp_recv(k->handle, buf, len, timeout_ms, 0, 0);
}

int socket_listen(struct file *f, uint16_t port) {
    struct socket *k = f->priv;
    if (k->type != SOCK_TCP || k->connected || k->listening)
        return -EINVAL;
    int l = tcp_listen(port);
    if (l < 0)
        return l;
    k->handle = l;
    k->port = port;
    k->listening = 1;
    return 0;
}

int socket_accept(struct file *f, int timeout_ms, uint32_t *ip, struct file **out) {
    struct socket *k = f->priv;
    if (!k->listening)
        return -EINVAL;
    uint16_t port;
    int conn = tcp_accept(k->handle, timeout_ms, ip, &port);
    if (conn < 0)
        return conn;
    struct socket *n = alloc(SOCK_TCP);
    if (!n) {
        tcp_close(conn);
        return -ENOMEM;
    }
    n->handle = conn;
    n->ip = ip ? *ip : 0;
    n->port = port;
    n->connected = 1;
    int r = wrap(n, out);
    if (r) {
        tcp_close(conn);
        n->used = 0;
    }
    return r;
}
