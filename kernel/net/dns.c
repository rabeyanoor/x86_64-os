#include <net/net.h>
#include <lib/string.h>

static int parse_ip(const char *s, uint32_t *ip) {
    uint32_t v = 0;
    for (int part = 0; part < 4; part++) {
        if (*s < '0' || *s > '9')
            return -1;
        uint32_t n = 0;
        while (*s >= '0' && *s <= '9')
            n = n * 10 + (uint32_t)(*s++ - '0');
        if (n > 255)
            return -1;
        v = v << 8 | n;
        if (part < 3 && *s++ != '.')
            return -1;
    }
    if (*s)
        return -1;
    *ip = v;
    return 0;
}

static int skip_name(const uint8_t *m, int len, int i) {
    while (i < len) {
        if (m[i] == 0)
            return i + 1;
        if ((m[i] & 0xC0) == 0xC0)
            return i + 2;
        i += m[i] + 1;
    }
    return -1;
}

int dns_resolve(const char *name, uint32_t *ip) {
    if (parse_ip(name, ip) == 0)
        return 0;
    if (!net_cfg.up || !net_cfg.dns)
        return -EHOSTUNREACH;
    uint8_t q[512];
    memset(q, 0, 12);
    uint16_t id = 0x4D31;
    q[0] = id >> 8;
    q[1] = id & 0xFF;
    q[2] = 0x01;
    q[5] = 1;
    int n = 12;
    const char *p = name;
    while (*p) {
        const char *dot = p;
        while (*dot && *dot != '.')
            dot++;
        int l = (int)(dot - p);
        if (l == 0 || l > 63 || n + l + 6 > (int)sizeof q)
            return -EINVAL;
        q[n++] = (uint8_t)l;
        memcpy(q + n, p, l);
        n += l;
        p = *dot ? dot + 1 : dot;
    }
    q[n++] = 0;
    q[n++] = 0; q[n++] = 1;
    q[n++] = 0; q[n++] = 1;

    int sock = udp_open(0);
    if (sock < 0)
        return -ENOMEM;
    int result = -ETIMEDOUT;
    for (int attempt = 0; attempt < 3 && result == -ETIMEDOUT; attempt++) {
        udp_send(udp_port(sock), net_cfg.dns, 53, q, n);
        uint8_t r[512];
        int len = udp_recv(sock, r, sizeof r, 1500, 0, 0);
        if (len < 12 || r[0] != q[0] || r[1] != q[1])
            continue;
        if ((r[3] & 0x0F) != 0) {
            result = -ENOENT;
            break;
        }
        int answers = r[6] << 8 | r[7];
        int i = skip_name(r, len, 12);
        if (i < 0)
            break;
        i += 4;
        result = -ENOENT;
        for (int a = 0; a < answers && i > 0 && i + 10 <= len; a++) {
            i = skip_name(r, len, i);
            if (i < 0 || i + 10 > len)
                break;
            int type = r[i] << 8 | r[i + 1];
            int rdlen = r[i + 8] << 8 | r[i + 9];
            i += 10;
            if (type == 1 && rdlen == 4 && i + 4 <= len) {
                *ip = (uint32_t)r[i] << 24 | (uint32_t)r[i + 1] << 16 | (uint32_t)r[i + 2] << 8 | r[i + 3];
                result = 0;
                break;
            }
            i += rdlen;
        }
    }
    udp_close(sock);
    return result;
}
