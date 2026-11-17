#include <net/net.h>
#include <process/scheduler.h>
#include <lib/string.h>
#include <kernel/printk.h>

struct net_config net_cfg;
int net_block_incoming;
uint64_t net_blocked;
const struct nic *net_nic;

static const struct nic virtio_nic = { "virtio-net", virtio_net_send, virtio_net_poll, virtio_net_wait };

static const uint8_t broadcast[ETH_ALEN] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

uint16_t net_checksum(const void *data, uint64_t len, uint32_t sum) {
    const uint8_t *p = data;
    while (len > 1) {
        sum += (uint32_t)p[0] << 8 | p[1];
        p += 2;
        len -= 2;
    }
    if (len)
        sum += (uint32_t)p[0] << 8;
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return htons((uint16_t)~sum);
}

int eth_send(const uint8_t *dst, uint16_t type, const void *payload, uint64_t len) {
    uint8_t frame[ETH_MTU + 14];
    if (len > ETH_MTU)
        return -EINVAL;
    memcpy(frame, dst ? dst : broadcast, ETH_ALEN);
    memcpy(frame + 6, net_cfg.mac, ETH_ALEN);
    frame[12] = type >> 8;
    frame[13] = type & 0xFF;
    memcpy(frame + 14, payload, len);
    uint64_t total = len + 14 < 60 ? 60 : len + 14;
    if (len + 14 < 60)
        memset(frame + 14 + len, 0, 60 - 14 - len);
    return net_nic ? net_nic->send(frame, total) : -EIO;
}

void eth_receive(const uint8_t *frame, uint64_t len) {
    if (len < 14)
        return;
    if (memcmp(frame, net_cfg.mac, ETH_ALEN) != 0 && memcmp(frame, broadcast, ETH_ALEN) != 0) {
        net_cfg.dropped++;
        return;
    }
    uint16_t type = (uint16_t)(frame[12] << 8 | frame[13]);
    if (type == ETH_TYPE_ARP)
        arp_receive(frame + 14, len - 14);
    else if (type == ETH_TYPE_IPV4) {
        if (len >= 34 && net_cfg.ip && net_cfg.netmask) {
            uint32_t src = (uint32_t)frame[26] << 24 | (uint32_t)frame[27] << 16 | (uint32_t)frame[28] << 8 | frame[29];
            if ((src & net_cfg.netmask) == (net_cfg.ip & net_cfg.netmask))
                arp_learn(src, frame + 6);
        }
        ipv4_receive(frame + 14, len - 14);
    }
    else
        net_cfg.dropped++;
}

static void netd(void *arg) {
    (void)arg;
    static uint8_t frame[2048];
    int quiet = 0, announced = 0;
    for (;;) {
        int n, any = 0;
        while ((n = net_nic->poll(frame, sizeof frame)) != 0) {
            if (n > 0)
                eth_receive(frame, n);
            any = 1;
        }
        if (net_nic->wait()) {
            if (!announced) {
                announced = 1;
                kprintf("[OK] Network: %s now waits for interrupts\n", net_nic->name);
            }
            continue;
        }
        quiet = any ? 0 : quiet + 1;
        sleep(quiet < 200 ? 1 : 5);
    }
}

static void dhcp_thread(void *arg) {
    (void)arg;
    if (dhcp_configure(3000) == 0) {
        net_cfg.dhcp = 1;
    } else {
        net_cfg.ip = IP4(10, 0, 2, 15);
        net_cfg.netmask = IP4(255, 255, 255, 0);
        net_cfg.gateway = IP4(10, 0, 2, 2);
        net_cfg.dns = IP4(10, 0, 2, 3);
    }
    net_cfg.up = 1;
    uint32_t ip = net_cfg.ip;
    kprintf("[OK] Network: %s address %u.%u.%u.%u\n", net_cfg.dhcp ? "DHCP" : "static",
            ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
}

void net_init(void) {
    if (virtio_net_init() == 0)
        net_nic = &virtio_nic;
    else if (e1000_init() != 0)
        return;
    thread_create("netd", netd, 0);
    thread_create("dhcp", dhcp_thread, 0);
}
