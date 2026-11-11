#include <net/net.h>
#include <lib/string.h>

static uint16_t next_id = 1;

int ipv4_send(uint32_t dst, uint8_t proto, const void *payload, uint64_t len) {
    if (len + 20 > ETH_MTU)
        return -EINVAL;
    uint8_t mac[ETH_ALEN];
    uint32_t hop = dst;
    if (dst != 0xFFFFFFFF && net_cfg.netmask && (dst & net_cfg.netmask) != (net_cfg.ip & net_cfg.netmask))
        hop = net_cfg.gateway;
    int r = arp_resolve(hop, mac, 1000);
    if (r)
        return r;
    uint8_t packet[ETH_MTU];
    uint8_t *h = packet;
    h[0] = 0x45;
    h[1] = 0;
    uint16_t total = htons((uint16_t)(len + 20)), id = htons(next_id++);
    memcpy(h + 2, &total, 2);
    memcpy(h + 4, &id, 2);
    h[6] = 0x40;
    h[7] = 0;
    h[8] = 64;
    h[9] = proto;
    h[10] = h[11] = 0;
    uint32_t s = htonl(net_cfg.ip), d = htonl(dst);
    memcpy(h + 12, &s, 4);
    memcpy(h + 16, &d, 4);
    uint16_t sum = net_checksum(h, 20, 0);
    memcpy(h + 10, &sum, 2);
    memcpy(packet + 20, payload, len);
    return eth_send(mac, ETH_TYPE_IPV4, packet, len + 20);
}

void ipv4_receive(const uint8_t *p, uint64_t len) {
    if (len < 20 || (p[0] >> 4) != 4)
        return;
    uint64_t ihl = (p[0] & 15) * 4;
    uint16_t total = (uint16_t)(p[2] << 8 | p[3]);
    if (ihl < 20 || total > len || total < ihl || net_checksum(p, ihl, 0) != 0)
        return;
    if ((p[6] & 0x3F) || p[7])
        return;
    uint32_t src, dst;
    memcpy(&src, p + 12, 4);
    memcpy(&dst, p + 16, 4);
    src = ntohl(src);
    dst = ntohl(dst);
    if (net_cfg.ip && dst != net_cfg.ip && dst != 0xFFFFFFFF)
        return;
    const uint8_t *data = p + ihl;
    uint64_t n = total - ihl;
    switch (p[9]) {
    case IP_PROTO_ICMP: icmp_receive(src, data, n); break;
    case IP_PROTO_UDP: udp_receive(src, data, n); break;
    case IP_PROTO_TCP: tcp_receive(src, data, n); break;
    }
}
