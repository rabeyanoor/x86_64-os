#include <net/net.h>
#include <drivers/timer.h>
#include <lib/string.h>

#define DHCP_DISCOVER 1
#define DHCP_OFFER    2
#define DHCP_REQUEST  3
#define DHCP_ACK      5

struct lease {
    uint32_t ip, server, mask, router, dns;
    int type;
};

static int build(uint8_t *m, uint32_t xid, int type, uint32_t want_ip, uint32_t server) {
    memset(m, 0, 300);
    m[0] = 1;
    m[1] = 1;
    m[2] = 6;
    uint32_t x = htonl(xid);
    memcpy(m + 4, &x, 4);
    m[10] = 0x80;
    memcpy(m + 28, net_cfg.mac, ETH_ALEN);
    m[236] = 99; m[237] = 130; m[238] = 83; m[239] = 99;
    int n = 240;
    m[n++] = 53; m[n++] = 1; m[n++] = (uint8_t)type;
    if (want_ip) {
        uint32_t v = htonl(want_ip);
        m[n++] = 50; m[n++] = 4;
        memcpy(m + n, &v, 4);
        n += 4;
    }
    if (server) {
        uint32_t v = htonl(server);
        m[n++] = 54; m[n++] = 4;
        memcpy(m + n, &v, 4);
        n += 4;
    }
    m[n++] = 55; m[n++] = 3; m[n++] = 1; m[n++] = 3; m[n++] = 6;
    m[n++] = 255;
    return n < 300 ? 300 : n;
}

static uint32_t get32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return ntohl(v);
}

static int parse(const uint8_t *m, int len, uint32_t xid, struct lease *l) {
    if (len < 240 || m[0] != 2 || get32(m + 4) != xid || get32(m + 236) != 0x63825363)
        return -1;
    memset(l, 0, sizeof *l);
    l->ip = get32(m + 16);
    for (int i = 240; i < len && m[i] != 255;) {
        if (m[i] == 0) {
            i++;
            continue;
        }
        int code = m[i], n = m[i + 1];
        const uint8_t *v = m + i + 2;
        if (code == 53 && n >= 1) l->type = v[0];
        if (code == 54 && n >= 4) l->server = get32(v);
        if (code == 1 && n >= 4) l->mask = get32(v);
        if (code == 3 && n >= 4) l->router = get32(v);
        if (code == 6 && n >= 4) l->dns = get32(v);
        i += 2 + n;
    }
    return 0;
}

static int exchange(int sock, uint32_t xid, int type, uint32_t want, uint32_t server,
                    int expect, struct lease *l, int timeout_ms) {
    uint8_t msg[576];
    int n = build(msg, xid, type, want, server);
    if (udp_send(68, 0xFFFFFFFF, 67, msg, n) < 0)
        return -1;
    uint64_t start = uptime_ms();
    while (uptime_ms() - start < (uint64_t)timeout_ms) {
        int got = udp_recv(sock, msg, sizeof msg, 200, 0, 0);
        if (got > 0 && parse(msg, got, xid, l) == 0 && l->type == expect)
            return 0;
    }
    return -1;
}

int dhcp_configure(int timeout_ms) {
    int sock = udp_open(68);
    if (sock < 0)
        return -1;
    uint32_t xid = 0x4D4E0000u | (uint32_t)(uptime_ms() & 0xFFFF);
    struct lease offer, ack;
    int r = exchange(sock, xid, DHCP_DISCOVER, 0, 0, DHCP_OFFER, &offer, timeout_ms);
    if (r == 0)
        r = exchange(sock, xid, DHCP_REQUEST, offer.ip, offer.server, DHCP_ACK, &ack, timeout_ms);
    udp_close(sock);
    if (r)
        return -1;
    net_cfg.ip = ack.ip;
    net_cfg.netmask = ack.mask ? ack.mask : IP4(255, 255, 255, 0);
    net_cfg.gateway = ack.router;
    net_cfg.dns = ack.dns ? ack.dns : ack.router;
    return 0;
}
