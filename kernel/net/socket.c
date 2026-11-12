#include <net/net.h>
#include <arch/io.h>
#include <lib/string.h>

#define SOCKETS 16

struct socket {
    int used, type, owner;
    int handle;
    uint32_t ip;
    uint16_t port;
    int connected;
    int listening;
};

static struct socket socks[SOCKETS];

static struct socket *get(int s, int owner) {
    if (s < 0 || s >= SOCKETS || !socks[s].used || socks[s].owner != owner)
        return 0;
    return &socks[s];
}

int socket_create(int type, int owner) {
    if (type != SOCK_UDP && type != SOCK_TCP)
        return -EINVAL;
    uint64_t flags = irq_save();
    int id = -ENOMEM;
    for (int i = 0; i < SOCKETS; i++) {
        if (!socks[i].used) {
            memset(&socks[i], 0, sizeof socks[i]);
            socks[i].used = 1;
            socks[i].type = type;
            socks[i].owner = owner;
            socks[i].handle = -1;
            id = i;
            break;
        }
    }
    irq_restore(flags);
    if (id >= 0 && type == SOCK_UDP) {
        socks[id].handle = udp_open(0);
        if (socks[id].handle < 0) {
            socks[id].used = 0;
            return -ENOMEM;
        }
    }
    return id;
}

int socket_connect_as(int s, int owner, uint32_t ip, uint16_t port) {
    struct socket *k = get(s, owner);
    if (!k || k->connected)
        return -EBADF;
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

int64_t socket_send_as(int s, int owner, const void *buf, uint64_t len) {
    struct socket *k = get(s, owner);
    if (!k || !k->connected)
        return -EBADF;
    if (k->type == SOCK_TCP)
        return tcp_send(k->handle, buf, len);
    return udp_send(udp_port(k->handle), k->ip, k->port, buf, len);
}

int64_t socket_recv_as(int s, int owner, void *buf, uint64_t len, int timeout_ms) {
    struct socket *k = get(s, owner);
    if (!k)
        return -EBADF;
    if (k->type == SOCK_TCP)
        return k->connected ? tcp_recv(k->handle, buf, len, timeout_ms) : -EBADF;
    return udp_recv(k->handle, buf, len, timeout_ms, 0, 0);
}

int socket_close_as(int s, int owner) {
    struct socket *k = get(s, owner);
    if (!k)
        return -EBADF;
    if (k->type == SOCK_TCP && k->listening)
        tcp_unlisten(k->handle);
    else if (k->type == SOCK_TCP && k->handle >= 0)
        tcp_close(k->handle);
    if (k->type == SOCK_UDP)
        udp_close(k->handle);
    k->used = 0;
    return 0;
}

void socket_close_owner(int owner) {
    for (int i = 0; i < SOCKETS; i++)
        if (socks[i].used && socks[i].owner == owner)
            socket_close_as(i, owner);
}

int socket_listen_as(int s, int owner, uint16_t port) {
    struct socket *k = get(s, owner);
    if (!k || k->type != SOCK_TCP || k->connected || k->listening)
        return -EBADF;
    int l = tcp_listen(port);
    if (l < 0)
        return l;
    k->handle = l;
    k->port = port;
    k->listening = 1;
    return 0;
}

int socket_accept_as(int s, int owner, int timeout_ms, uint32_t *ip) {
    struct socket *k = get(s, owner);
    if (!k || !k->listening)
        return -EBADF;
    uint16_t port;
    int conn = tcp_accept(k->handle, timeout_ms, ip, &port);
    if (conn < 0)
        return conn;
    int id = socket_create(SOCK_TCP, owner);
    if (id < 0) {
        tcp_close(conn);
        return id;
    }
    socks[id].handle = conn;
    socks[id].ip = ip ? *ip : 0;
    socks[id].port = port;
    socks[id].connected = 1;
    return id;
}
