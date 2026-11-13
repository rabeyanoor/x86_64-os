#include <net/net.h>
#include <process/scheduler.h>
#include <sync/sync.h>
#include <drivers/timer.h>
#include <arch/io.h>
#include <lib/string.h>

#define UDP_SOCKETS 16
#define UDP_QUEUE   8

struct datagram {
    uint8_t data[ETH_MTU];
    uint16_t len, port;
    uint32_t from;
};

struct udp_socket {
    int used;
    uint16_t port;
    struct datagram queue[UDP_QUEUE];
    int head, count;
};

static struct udp_socket sockets[UDP_SOCKETS];
static uint16_t next_port = 49152;

static uint16_t udp_checksum(uint32_t src, uint32_t dst, const uint8_t *seg, uint16_t len) {
    uint32_t sum = (src >> 16) + (src & 0xFFFF) + (dst >> 16) + (dst & 0xFFFF) + IP_PROTO_UDP + len;
    uint16_t c = net_checksum(seg, len, sum);
    return c ? c : 0xFFFF;
}

int udp_send(uint16_t src_port, uint32_t dst, uint16_t dst_port, const void *data, uint64_t len) {
    if (len > ETH_MTU - 28)
        return -EINVAL;
    uint8_t seg[ETH_MTU];
    uint16_t total = (uint16_t)(len + 8);
    seg[0] = src_port >> 8;
    seg[1] = src_port & 0xFF;
    seg[2] = dst_port >> 8;
    seg[3] = dst_port & 0xFF;
    seg[4] = total >> 8;
    seg[5] = total & 0xFF;
    seg[6] = seg[7] = 0;
    memcpy(seg + 8, data, len);
    uint16_t c = udp_checksum(net_cfg.ip, dst, seg, total);
    memcpy(seg + 6, &c, 2);
    int r = ipv4_send(dst, IP_PROTO_UDP, seg, total);
    return r ? r : (int)len;
}

void udp_receive(uint32_t src, const uint8_t *p, uint64_t len) {
    if (len < 8)
        return;
    uint16_t sport = (uint16_t)(p[0] << 8 | p[1]), dport = (uint16_t)(p[2] << 8 | p[3]);
    uint16_t total = (uint16_t)(p[4] << 8 | p[5]);
    if (total < 8 || total > len)
        return;
    uint64_t flags = irq_save();
    for (int i = 0; i < UDP_SOCKETS; i++) {
        struct udp_socket *s = &sockets[i];
        if (!s->used || s->port != dport || s->count == UDP_QUEUE)
            continue;
        struct datagram *d = &s->queue[(s->head + s->count) % UDP_QUEUE];
        d->len = total - 8;
        memcpy(d->data, p + 8, d->len);
        d->from = src;
        d->port = sport;
        s->count++;
        break;
    }
    irq_restore(flags);
}

int udp_open(uint16_t port) {
    uint64_t flags = irq_save();
    int r = -ENOMEM;
    for (int i = 0; i < UDP_SOCKETS; i++) {
        if (sockets[i].used)
            continue;
        if (!port) {
            port = next_port++;
            if (next_port == 0)
                next_port = 49152;
        }
        memset(&sockets[i], 0, sizeof sockets[i]);
        sockets[i].used = 1;
        sockets[i].port = port;
        r = i;
        break;
    }
    irq_restore(flags);
    return r;
}

void udp_close(int sock) {
    if (sock >= 0 && sock < UDP_SOCKETS)
        sockets[sock].used = 0;
}

uint16_t udp_port(int sock) {
    return sock >= 0 && sock < UDP_SOCKETS ? sockets[sock].port : 0;
}

int udp_recv(int sock, void *buf, uint64_t max, int timeout_ms, uint32_t *from, uint16_t *from_port) {
    if (sock < 0 || sock >= UDP_SOCKETS || !sockets[sock].used)
        return -EBADF;
    struct udp_socket *s = &sockets[sock];
    uint64_t start = uptime_ms();
    for (;;) {
        uint64_t flags = irq_save();
        if (s->count) {
            struct datagram *d = &s->queue[s->head];
            uint64_t n = d->len < max ? d->len : max;
            memcpy(buf, d->data, n);
            if (from)
                *from = d->from;
            if (from_port)
                *from_port = d->port;
            s->head = (s->head + 1) % UDP_QUEUE;
            s->count--;
            irq_restore(flags);
            return (int)n;
        }
        irq_restore(flags);
        if (timeout_ms >= 0 && uptime_ms() - start >= (uint64_t)timeout_ms)
            return -ETIMEDOUT;
        if (thread_killed(thread_current()))
            return -EINTR;
        sleep(1);
    }
}

int udp_poll(int sock) {
    if (sock < 0 || sock >= UDP_SOCKETS || !sockets[sock].used)
        return POLLERR;
    return POLLOUT | (sockets[sock].count ? POLLIN : 0);
}
