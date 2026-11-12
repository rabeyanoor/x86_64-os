#include <net/net.h>
#include <process/scheduler.h>
#include <arch/io.h>
#include <lib/string.h>

#define ARP_ENTRIES 16

struct arp_entry {
    uint32_t ip;
    uint8_t mac[ETH_ALEN];
    int used;
};

static struct arp_entry table[ARP_ENTRIES];
static int next_slot;

void arp_learn(uint32_t ip, const uint8_t *mac) {
    uint64_t flags = irq_save();
    int slot = -1;
    for (int i = 0; i < ARP_ENTRIES; i++)
        if (table[i].used && table[i].ip == ip)
            slot = i;
    if (slot < 0) {
        slot = next_slot;
        next_slot = (next_slot + 1) % ARP_ENTRIES;
    }
    table[slot].ip = ip;
    memcpy(table[slot].mac, mac, ETH_ALEN);
    table[slot].used = 1;
    irq_restore(flags);
}

static int lookup(uint32_t ip, uint8_t *mac) {
    uint64_t flags = irq_save();
    int found = 0;
    for (int i = 0; i < ARP_ENTRIES; i++) {
        if (table[i].used && table[i].ip == ip) {
            memcpy(mac, table[i].mac, ETH_ALEN);
            found = 1;
        }
    }
    irq_restore(flags);
    return found;
}

static void send_arp(uint16_t op, const uint8_t *target_mac, uint32_t target_ip) {
    uint8_t p[28];
    p[0] = 0; p[1] = 1;
    p[2] = 0x08; p[3] = 0x00;
    p[4] = 6; p[5] = 4;
    p[6] = 0; p[7] = (uint8_t)op;
    memcpy(p + 8, net_cfg.mac, ETH_ALEN);
    uint32_t sip = htonl(net_cfg.ip), tip = htonl(target_ip);
    memcpy(p + 14, &sip, 4);
    if (target_mac)
        memcpy(p + 18, target_mac, ETH_ALEN);
    else
        memset(p + 18, 0, ETH_ALEN);
    memcpy(p + 24, &tip, 4);
    eth_send(op == 2 ? target_mac : 0, ETH_TYPE_ARP, p, sizeof p);
}

void arp_receive(const uint8_t *p, uint64_t len) {
    if (len < 28 || p[4] != 6 || p[5] != 4)
        return;
    uint16_t op = (uint16_t)(p[6] << 8 | p[7]);
    uint32_t sip, tip;
    memcpy(&sip, p + 14, 4);
    memcpy(&tip, p + 24, 4);
    sip = ntohl(sip);
    tip = ntohl(tip);
    if (sip)
        arp_learn(sip, p + 8);
    if (op == 1 && net_cfg.ip && tip == net_cfg.ip)
        send_arp(2, p + 8, sip);
}

int arp_resolve(uint32_t ip, uint8_t *mac, int timeout_ms) {
    if (ip == 0xFFFFFFFF) {
        memset(mac, 0xFF, ETH_ALEN);
        return 0;
    }
    for (int waited = 0; waited <= timeout_ms; waited += 10) {
        if (lookup(ip, mac))
            return 0;
        if (waited % 300 == 0)
            send_arp(1, 0, ip);
        sleep(10);
    }
    return -EHOSTUNREACH;
}

int arp_entry(int index, uint32_t *ip, uint8_t *mac) {
    int n = 0;
    for (int i = 0; i < ARP_ENTRIES; i++) {
        if (!table[i].used)
            continue;
        if (n++ == index) {
            *ip = table[i].ip;
            memcpy(mac, table[i].mac, ETH_ALEN);
            return 1;
        }
    }
    return 0;
}
