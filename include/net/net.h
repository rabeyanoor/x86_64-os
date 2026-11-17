#pragma once

#include <stdint.h>
#include <uapi/abi.h>

#define ETH_ALEN      6
#define ETH_TYPE_IPV4 0x0800
#define ETH_TYPE_ARP  0x0806
#define ETH_MTU       1500

#define IP_PROTO_ICMP 1
#define IP_PROTO_TCP  6
#define IP_PROTO_UDP  17

static inline uint16_t htons(uint16_t v) { return (uint16_t)(v << 8 | v >> 8); }
static inline uint32_t htonl(uint32_t v) { return __builtin_bswap32(v); }
static inline uint32_t ntohl(uint32_t v) { return __builtin_bswap32(v); }

#define IP4(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))

struct net_config {
    uint8_t mac[ETH_ALEN];
    uint32_t ip, netmask, gateway, dns;
    int up, dhcp;
    uint64_t rx_packets, tx_packets, rx_bytes, tx_bytes, dropped;
};

extern struct net_config net_cfg;
extern int net_block_incoming;
extern uint64_t net_blocked;

struct nic {
    const char *name;
    int (*send)(const void *frame, uint64_t len);
    int (*poll)(void *frame, uint64_t max);
    int (*wait)(void);
};

extern const struct nic *net_nic;

int virtio_net_init(void);
int virtio_net_send(const void *frame, uint64_t len);
int virtio_net_poll(void *frame, uint64_t max);
int virtio_net_wait(void);
int e1000_init(void);

void net_init(void);
uint16_t net_checksum(const void *data, uint64_t len, uint32_t initial);

int eth_send(const uint8_t *dst, uint16_t type, const void *payload, uint64_t len);
void eth_receive(const uint8_t *frame, uint64_t len);

void arp_receive(const uint8_t *packet, uint64_t len);
void arp_learn(uint32_t ip, const uint8_t *mac);
int arp_resolve(uint32_t ip, uint8_t *mac, int timeout_ms);
int arp_entry(int index, uint32_t *ip, uint8_t *mac);

int ipv4_send(uint32_t dst, uint8_t proto, const void *payload, uint64_t len);
void ipv4_receive(const uint8_t *packet, uint64_t len);

void icmp_receive(uint32_t src, const uint8_t *packet, uint64_t len);
int icmp_ping(uint32_t dst, uint16_t seq, int timeout_ms, int *ttl);

void udp_receive(uint32_t src, const uint8_t *packet, uint64_t len);
int udp_send(uint16_t src_port, uint32_t dst, uint16_t dst_port, const void *data, uint64_t len);
int udp_open(uint16_t port);
void udp_close(int sock);
int udp_recv(int sock, void *buf, uint64_t max, int timeout_ms, uint32_t *from, uint16_t *from_port);
uint16_t udp_port(int sock);

int dhcp_configure(int timeout_ms);
int dns_resolve(const char *name, uint32_t *ip);

void tcp_receive(uint32_t src, const uint8_t *packet, uint64_t len);
int tcp_connect(uint32_t dst, uint16_t port, int timeout_ms);
int64_t tcp_send(int conn, const void *data, uint64_t len);
int64_t tcp_recv(int conn, void *buf, uint64_t max, int timeout_ms);
void tcp_close(int conn);
int tcp_listen(uint16_t port);
int tcp_accept(int listener, int timeout_ms, uint32_t *ip, uint16_t *port);
void tcp_unlisten(int listener);

int tcp_poll(int conn);
int tcp_listener_poll(int listener);
int udp_poll(int sock);

struct file;
int socket_open(int type, struct file **out);
int socket_check(struct file *f);
int socket_connect(struct file *f, uint32_t ip, uint16_t port);
int64_t socket_send(struct file *f, const void *buf, uint64_t len);
int64_t socket_recv(struct file *f, void *buf, uint64_t len, int timeout_ms);
int socket_listen(struct file *f, uint16_t port);
int socket_accept(struct file *f, int timeout_ms, uint32_t *ip, struct file **out);
