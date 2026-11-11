#include <libc.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        puts("usage: nslookup <name>");
        return 1;
    }
    struct net_info n;
    netinfo(&n);
    char dns[16];
    format_ip(n.dns, dns);
    printf("Server:  %s\n", dns);
    uint32_t ip;
    if (resolve(argv[1], &ip) < 0) {
        printf("nslookup: %s: %s\n", argv[1], strerror(errno));
        return 1;
    }
    char addr[16];
    format_ip(ip, addr);
    printf("Name:    %s\nAddress: %s\n", argv[1], addr);
    return 0;
}
