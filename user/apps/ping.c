#include <libc.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: ping <host> [count]");
        return 1;
    }
    int count = argc > 2 ? atoi(argv[2]) : 4;
    uint32_t ip;
    if (resolve(argv[1], &ip) < 0) {
        printf("ping: %s: %s\n", argv[1], strerror(errno));
        return 1;
    }
    char addr[16];
    format_ip(ip, addr);
    printf("PING %s (%s): 32 data bytes\n", argv[1], addr);
    int received = 0;
    uint64_t total = 0, min = ~0ULL, max = 0;
    for (int seq = 1; seq <= count; seq++) {
        int rtt = ping(ip, seq, 2000);
        if (rtt < 0) {
            printf("from %s: icmp_seq=%d %s\n", addr, seq, strerror(errno));
        } else {
            printf("40 bytes from %s: icmp_seq=%d time=%d ms\n", addr, seq, rtt);
            received++;
            total += rtt;
            if ((uint64_t)rtt < min) min = rtt;
            if ((uint64_t)rtt > max) max = rtt;
        }
        if (seq < count)
            sleep_ms(500);
    }
    printf("--- %s ping statistics ---\n", argv[1]);
    printf("%d packets transmitted, %d received, %d%% packet loss\n", count, received,
           (count - received) * 100 / count);
    if (received)
        printf("round-trip min/avg/max = %lu/%lu/%lu ms\n", min, total / received, max);
    return received ? 0 : 1;
}
