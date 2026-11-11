#include <libc.h>

int main(void) {
    struct net_info n;
    if (netinfo(&n) < 0) {
        perror("ifconfig");
        return 1;
    }
    if (!n.mac[0] && !n.mac[1] && !n.mac[2] && !n.mac[3] && !n.mac[4] && !n.mac[5]) {
        puts("eth0: no network device (start QEMU with a virtio-net device)");
        return 1;
    }
    char ip[16], mask[16], gw[16], dns[16];
    format_ip(n.ip, ip);
    format_ip(n.netmask, mask);
    format_ip(n.gateway, gw);
    format_ip(n.dns, dns);
    printf("eth0: %s  virtio-net\n", n.up ? "UP" : "DOWN");
    printf("    ether   %02x:%02x:%02x:%02x:%02x:%02x\n", n.mac[0], n.mac[1], n.mac[2], n.mac[3], n.mac[4], n.mac[5]);
    printf("    inet    %s  netmask %s  (%s)\n", ip, mask, n.dhcp ? "DHCP" : "static");
    printf("    gateway %s  dns %s\n", gw, dns);
    printf("    RX packets %lu  bytes %lu  dropped %lu\n", n.rx_packets, n.rx_bytes, n.dropped);
    printf("    TX packets %lu  bytes %lu\n", n.tx_packets, n.tx_bytes);
    return 0;
}
