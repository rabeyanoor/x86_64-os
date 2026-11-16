#include <net/net.h>
#include <process/scheduler.h>
#include <sync/sync.h>
#include <drivers/timer.h>
#include <arch/io.h>
#include <lib/string.h>

#define TCP_CONNS 8
#define RX_SIZE   16384
#define MSS       1024

#define FIN 0x01
#define SYN 0x02
#define RST 0x04
#define PSH 0x08
#define ACK 0x10

enum { CLOSED, SYN_SENT, SYN_RCVD, ESTABLISHED, FIN_SENT };

#define LISTENERS 4
#define BACKLOG   8

struct tcb {
    int used, state;
    uint32_t rip;
    uint16_t lport, rport;
    uint32_t iss, snd_una, snd_nxt, rcv_nxt;
    uint8_t rx[RX_SIZE];
    uint32_t rx_len;
    int peer_closed, reset;
    int listener;
};

static struct tcb conns[TCP_CONNS];

struct listener {
    int used;
    uint16_t port;
    int queue[BACKLOG];
    int head, count;
};

static struct listener listeners[LISTENERS];
static uint16_t next_port = 50000;

static int seq_after(uint32_t a, uint32_t b) {
    return (int32_t)(a - b) > 0;
}

static int send_segment(struct tcb *t, uint8_t flags, uint32_t seq, const void *data, uint64_t len) {
    uint8_t seg[ETH_MTU];
    int hlen = flags & SYN ? 24 : 20;
    memset(seg, 0, hlen);
    seg[0] = t->lport >> 8; seg[1] = t->lport & 0xFF;
    seg[2] = t->rport >> 8; seg[3] = t->rport & 0xFF;
    uint32_t s = htonl(seq), a = htonl(t->rcv_nxt);
    memcpy(seg + 4, &s, 4);
    memcpy(seg + 8, &a, 4);
    seg[12] = (uint8_t)((hlen / 4) << 4);
    seg[13] = flags;
    uint16_t win = htons((uint16_t)(RX_SIZE - t->rx_len > 65535 ? 65535 : RX_SIZE - t->rx_len));
    memcpy(seg + 14, &win, 2);
    if (flags & SYN) {
        seg[20] = 2; seg[21] = 4;
        seg[22] = MSS >> 8; seg[23] = MSS & 0xFF;
    }
    memcpy(seg + hlen, data, len);
    uint16_t total = (uint16_t)(hlen + len);
    uint32_t src = net_cfg.ip, dst = t->rip;
    uint32_t sum = (src >> 16) + (src & 0xFFFF) + (dst >> 16) + (dst & 0xFFFF) + IP_PROTO_TCP + total;
    uint16_t c = net_checksum(seg, total, sum);
    memcpy(seg + 16, &c, 2);
    return ipv4_send(t->rip, IP_PROTO_TCP, seg, total);
}

static void send_reset(uint32_t dst, uint16_t lport, uint16_t rport, uint32_t seq, uint32_t ack) {
    uint8_t seg[20];
    memset(seg, 0, sizeof seg);
    seg[0] = lport >> 8; seg[1] = lport & 0xFF;
    seg[2] = rport >> 8; seg[3] = rport & 0xFF;
    uint32_t s = htonl(seq), a = htonl(ack);
    memcpy(seg + 4, &s, 4);
    memcpy(seg + 8, &a, 4);
    seg[12] = 5 << 4;
    seg[13] = RST | ACK;
    uint32_t src = net_cfg.ip;
    uint32_t sum = (src >> 16) + (src & 0xFFFF) + (dst >> 16) + (dst & 0xFFFF) + IP_PROTO_TCP + sizeof seg;
    uint16_t c = net_checksum(seg, sizeof seg, sum);
    memcpy(seg + 16, &c, 2);
    ipv4_send(dst, IP_PROTO_TCP, seg, sizeof seg);
}

void tcp_receive(uint32_t src, const uint8_t *p, uint64_t len) {
    if (len < 20)
        return;
    uint16_t sport = (uint16_t)(p[0] << 8 | p[1]), dport = (uint16_t)(p[2] << 8 | p[3]);
    uint32_t seq, ack;
    memcpy(&seq, p + 4, 4);
    memcpy(&ack, p + 8, 4);
    seq = ntohl(seq);
    ack = ntohl(ack);
    uint64_t hlen = (uint64_t)(p[12] >> 4) * 4;
    uint8_t flags = p[13];
    if (hlen < 20 || hlen > len)
        return;
    const uint8_t *data = p + hlen;
    uint32_t dlen = (uint32_t)(len - hlen);

    uint64_t irq = irq_save();
    struct tcb *t = 0;
    for (int i = 0; i < TCP_CONNS; i++)
        if (conns[i].used && conns[i].rip == src && conns[i].rport == sport && conns[i].lport == dport)
            t = &conns[i];
    if (!t) {
        struct listener *l = 0;
        for (int i = 0; i < LISTENERS; i++)
            if (listeners[i].used && listeners[i].port == dport)
                l = &listeners[i];
        if ((flags & SYN) && !(flags & ACK) && l && net_block_incoming) {
            net_blocked++;
            irq_restore(irq);
            return;
        }
        if ((flags & SYN) && !(flags & ACK) && l && l->count < BACKLOG) {
            for (int i = 0; i < TCP_CONNS && !t; i++) {
                if (conns[i].used)
                    continue;
                t = &conns[i];
                memset(t, 0, sizeof *t);
                t->used = 1;
                t->rip = src;
                t->rport = sport;
                t->lport = dport;
                t->iss = (uint32_t)(uptime_ms() * 2654435761u) ^ seq;
                t->snd_una = t->iss;
                t->snd_nxt = t->iss + 1;
                t->rcv_nxt = seq + 1;
                t->state = SYN_RCVD;
                t->listener = (int)(l - listeners);
            }
            irq_restore(irq);
            if (t)
                send_segment(t, SYN | ACK, t->iss, 0, 0);
            return;
        }
        irq_restore(irq);
        if (!(flags & RST))
            send_reset(src, dport, sport, (flags & ACK) ? ack : 0,
                       seq + dlen + ((flags & SYN) ? 1 : 0) + ((flags & FIN) ? 1 : 0));
        return;
    }
    if (flags & RST) {
        t->reset = 1;
        t->state = CLOSED;
        irq_restore(irq);
        return;
    }
    if (t->state == SYN_SENT) {
        if ((flags & (SYN | ACK)) == (SYN | ACK) && ack == t->iss + 1) {
            t->rcv_nxt = seq + 1;
            t->snd_una = ack;
            t->state = ESTABLISHED;
            irq_restore(irq);
            send_segment(t, ACK, t->snd_nxt, 0, 0);
            return;
        }
        irq_restore(irq);
        return;
    }
    if (t->state == SYN_RCVD) {
        if (!(flags & ACK) || ack != t->iss + 1) {
            irq_restore(irq);
            return;
        }
        t->snd_una = ack;
        t->state = ESTABLISHED;
        struct listener *l = &listeners[t->listener];
        if (l->used && l->count < BACKLOG) {
            l->queue[(l->head + l->count) % BACKLOG] = (int)(t - conns);
            l->count++;
        }
    }
    if ((flags & ACK) && seq_after(ack, t->snd_una) && !seq_after(ack, t->snd_nxt))
        t->snd_una = ack;
    int need_ack = 0;
    if (dlen) {
        need_ack = 1;
        if (seq == t->rcv_nxt && t->rx_len + dlen <= RX_SIZE) {
            memcpy(t->rx + t->rx_len, data, dlen);
            t->rx_len += dlen;
            t->rcv_nxt += dlen;
        }
    }
    if ((flags & FIN) && seq + dlen == t->rcv_nxt && !t->peer_closed) {
        t->rcv_nxt++;
        t->peer_closed = 1;
        need_ack = 1;
    }
    irq_restore(irq);
    if (need_ack)
        send_segment(t, ACK, t->snd_nxt, 0, 0);
}

static struct tcb *get(int conn) {
    if (conn < 0 || conn >= TCP_CONNS || !conns[conn].used)
        return 0;
    return &conns[conn];
}

int tcp_connect(uint32_t dst, uint16_t port, int timeout_ms) {
    if (!net_cfg.up)
        return -EHOSTUNREACH;
    uint64_t irq = irq_save();
    int id = -1;
    for (int i = 0; i < TCP_CONNS; i++) {
        if (!conns[i].used) {
            id = i;
            break;
        }
    }
    if (id < 0) {
        irq_restore(irq);
        return -ENOMEM;
    }
    struct tcb *t = &conns[id];
    memset(t, 0, sizeof *t);
    t->used = 1;
    t->rip = dst;
    t->rport = port;
    t->lport = next_port++;
    if (next_port > 60000)
        next_port = 50000;
    t->iss = (uint32_t)(uptime_ms() * 2654435761u);
    t->snd_una = t->iss;
    t->snd_nxt = t->iss + 1;
    t->state = SYN_SENT;
    irq_restore(irq);

    uint64_t start = uptime_ms(), last = 0;
    int first = 1;
    while (t->state == SYN_SENT && !t->reset) {
        uint64_t now = uptime_ms();
        if (now - start >= (uint64_t)timeout_ms)
            break;
        if (first || now - last >= 1000) {
            int r = send_segment(t, SYN, t->iss, 0, 0);
            if (r) {
                t->used = 0;
                return r;
            }
            last = now;
            first = 0;
        }
        sleep(2);
    }
    if (t->state != ESTABLISHED) {
        int r = t->reset ? -ECONNREFUSED : -ETIMEDOUT;
        t->used = 0;
        return r;
    }
    return id;
}

int64_t tcp_send(int conn, const void *data, uint64_t len) {
    struct tcb *t = get(conn);
    if (!t)
        return -EBADF;
    const uint8_t *p = data;
    uint64_t done = 0;
    while (done < len) {
        if (t->state != ESTABLISHED || t->reset)
            return done ? (int64_t)done : -ECONNREFUSED;
        uint32_t n = len - done > MSS ? MSS : (uint32_t)(len - done);
        uint32_t seq = t->snd_nxt;
        t->snd_nxt += n;
        int ok = 0;
        for (int attempt = 0; attempt < 6 && !ok; attempt++) {
            send_segment(t, ACK | PSH, seq, p + done, n);
            uint64_t start = uptime_ms();
            while (uptime_ms() - start < 500) {
                if (!seq_after(t->snd_nxt, t->snd_una)) {
                    ok = 1;
                    break;
                }
                if (t->reset)
                    break;
                sleep(1);
            }
        }
        if (!ok)
            return done ? (int64_t)done : -ETIMEDOUT;
        done += n;
    }
    return (int64_t)done;
}

int64_t tcp_recv(int conn, void *buf, uint64_t max, int timeout_ms) {
    struct tcb *t = get(conn);
    if (!t)
        return -EBADF;
    uint64_t start = uptime_ms();
    for (;;) {
        uint64_t irq = irq_save();
        if (t->rx_len) {
            uint32_t was = t->rx_len;
            uint64_t n = t->rx_len < max ? t->rx_len : max;
            memcpy(buf, t->rx, n);
            memmove(t->rx, t->rx + n, t->rx_len - n);
            t->rx_len -= (uint32_t)n;
            irq_restore(irq);
            if (was > RX_SIZE / 2)
                send_segment(t, ACK, t->snd_nxt, 0, 0);
            return (int64_t)n;
        }
        int closed = t->peer_closed || t->reset;
        irq_restore(irq);
        if (closed)
            return 0;
        if (timeout_ms >= 0 && uptime_ms() - start >= (uint64_t)timeout_ms)
            return -ETIMEDOUT;
        if (thread_killed(thread_current()))
            return -EINTR;
        sleep(1);
    }
}

void tcp_close(int conn) {
    struct tcb *t = get(conn);
    if (!t)
        return;
    if (t->state == ESTABLISHED && !t->reset) {
        send_segment(t, FIN | ACK, t->snd_nxt, 0, 0);
        t->snd_nxt++;
        t->state = FIN_SENT;
        uint64_t start = uptime_ms();
        while (uptime_ms() - start < 300 && seq_after(t->snd_nxt, t->snd_una) && !t->reset)
            sleep(2);
    }
    t->used = 0;
}

int tcp_listen(uint16_t port) {
    uint64_t irq = irq_save();
    int id = -ENOMEM;
    for (int i = 0; i < LISTENERS; i++)
        if (listeners[i].used && listeners[i].port == port)
            id = -EBUSY;
    for (int i = 0; i < LISTENERS && id == -ENOMEM; i++) {
        if (!listeners[i].used) {
            memset(&listeners[i], 0, sizeof listeners[i]);
            listeners[i].used = 1;
            listeners[i].port = port;
            id = i;
        }
    }
    irq_restore(irq);
    return id;
}

int tcp_accept(int listener, int timeout_ms, uint32_t *ip, uint16_t *port) {
    if (listener < 0 || listener >= LISTENERS || !listeners[listener].used)
        return -EBADF;
    struct listener *l = &listeners[listener];
    uint64_t start = uptime_ms();
    for (;;) {
        uint64_t irq = irq_save();
        if (l->count) {
            int conn = l->queue[l->head];
            l->head = (l->head + 1) % BACKLOG;
            l->count--;
            irq_restore(irq);
            if (ip)
                *ip = conns[conn].rip;
            if (port)
                *port = conns[conn].rport;
            return conn;
        }
        irq_restore(irq);
        if (timeout_ms >= 0 && uptime_ms() - start >= (uint64_t)timeout_ms)
            return -ETIMEDOUT;
        if (thread_killed(thread_current()))
            return -EINTR;
        sleep(2);
    }
}

void tcp_unlisten(int listener) {
    if (listener < 0 || listener >= LISTENERS)
        return;
    struct listener *l = &listeners[listener];
    while (l->count) {
        tcp_close(l->queue[l->head]);
        l->head = (l->head + 1) % BACKLOG;
        l->count--;
    }
    l->used = 0;
}

int tcp_poll(int conn) {
    struct tcb *t = get(conn);
    if (!t)
        return POLLERR;
    int r = POLLOUT;
    if (t->rx_len)
        r |= POLLIN;
    if (t->peer_closed || t->reset)
        r |= POLLIN | POLLHUP;
    return r;
}

int tcp_listener_poll(int listener) {
    if (listener < 0 || listener >= LISTENERS || !listeners[listener].used)
        return POLLERR;
    return listeners[listener].count ? POLLIN : 0;
}
