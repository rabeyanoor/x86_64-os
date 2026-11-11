#include <libc.h>

int main(void) {
    struct arp_info a;
    printf("%-16s %s\n", "ADDRESS", "HWADDRESS");
    for (int i = 0; arptable(i, &a) == 1; i++) {
        char ip[16];
        format_ip(a.ip, ip);
        printf("%-16s %02x:%02x:%02x:%02x:%02x:%02x\n", ip, a.mac[0], a.mac[1], a.mac[2], a.mac[3], a.mac[4], a.mac[5]);
    }
    return 0;
}
