#include <net/net.h>
#include <process/scheduler.h>
#include <drivers/timer.h>
#include <sync/sync.h>
#include <lib/string.h>

#define PING_ID 0x4D4F

static mutex_t ping_lock;
static volatile uint16_t wait_seq;
static volatile int got_reply;

void icmp_receive(uint32_t src, const uint8_t *p, uint64_t len) {
    if (len < 8 || net_checksum(p, len, 0) != 0)
        return;
    if (p[0] == 8 && net_block_incoming) {
        net_blocked++;
        return;
    }
    if (p[0] == 8 && len <= ETH_MTU - 20) {
        uint8_t reply[ETH_MTU];
        memcpy(reply, p, len);
        reply[0] = 0;
        reply[2] = reply[3] = 0;
        uint16_t sum = net_checksum(reply, len, 0);
        memcpy(reply + 2, &sum, 2);
        ipv4_send(src, IP_PROTO_ICMP, reply, len);
    } else if (p[0] == 0) {
        uint16_t id = (uint16_t)(p[4] << 8 | p[5]), seq = (uint16_t)(p[6] << 8 | p[7]);
        if (id == PING_ID && seq == wait_seq)
            got_reply = 1;
    }
}

int icmp_ping(uint32_t dst, uint16_t seq, int timeout_ms, int *ttl) {
    if (!net_cfg.up)
        return -EHOSTUNREACH;
    mutex_lock(&ping_lock);
    uint8_t p[40];
    memset(p, 0, sizeof p);
    p[0] = 8;
    p[4] = PING_ID >> 8;
    p[5] = PING_ID & 0xFF;
    p[6] = seq >> 8;
    p[7] = seq & 0xFF;
    memcpy(p + 8, "x86_64-os ping payload 0123456789ab", 32);
    uint16_t sum = net_checksum(p, sizeof p, 0);
    memcpy(p + 2, &sum, 2);
    wait_seq = seq;
    got_reply = 0;
    uint64_t start = uptime_ms();
    int r = ipv4_send(dst, IP_PROTO_ICMP, p, sizeof p);
    while (r == 0 && !got_reply && uptime_ms() - start < (uint64_t)timeout_ms)
        sleep(1);
    if (r == 0)
        r = got_reply ? (int)(uptime_ms() - start) : -ETIMEDOUT;
    if (ttl)
        *ttl = 64;
    mutex_unlock(&ping_lock);
    return r;
}
