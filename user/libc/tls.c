#include "libc.h"
#include "tls.h"
#include "crypto.h"
#include "sha256.h"

#define RECORD_MAX (16384 + 256)
#define HANDSHAKE_MAX 65536

struct tls {
    int sock;
    struct aes_gcm rx, tx;
    uint8_t rx_iv[12], tx_iv[12];
    uint64_t rx_seq, tx_seq;
    int encrypted_rx, closed;
    uint8_t record[5 + RECORD_MAX];
    uint8_t plain[RECORD_MAX];
    uint8_t out[5 + RECORD_MAX];
    uint8_t scratch[RECORD_MAX];
    int plain_len, plain_pos, plain_type;
};

static void fail(char *error, int size, const char *why) {
    if (error && size > 0) {
        strncpy(error, why, (size_t)size - 1);
        error[size - 1] = 0;
    }
}

static void random_bytes(uint8_t *out, int n) {
    int fd = open("/dev/urandom", O_READ);
    int got = fd >= 0 ? (int)read(fd, out, (uint64_t)n) : 0;
    if (fd >= 0)
        close(fd);
    uint64_t seed = uptime_ms() * 0x9E3779B97F4A7C15ULL ^ (uint64_t)out;
    for (int i = got > 0 ? got : 0; i < n; i++) {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        out[i] = (uint8_t)seed;
    }
}

static int read_exact(struct tls *t, uint8_t *buf, uint64_t len, int timeout_ms) {
    uint64_t got = 0;
    while (got < len) {
        int64_t n = recv(t->sock, buf + got, len - got, timeout_ms);
        if (n <= 0)
            return -1;
        got += (uint64_t)n;
    }
    return 0;
}

static int write_all(struct tls *t, const uint8_t *buf, uint64_t len) {
    uint64_t sent = 0;
    while (sent < len) {
        int64_t n = send(t->sock, buf + sent, len - sent);
        if (n <= 0)
            return -1;
        sent += (uint64_t)n;
    }
    return 0;
}

static void nonce(const uint8_t iv[12], uint64_t seq, uint8_t out[12]) {
    memcpy(out, iv, 12);
    for (int i = 0; i < 8; i++)
        out[11 - i] ^= (uint8_t)(seq >> (8 * i));
}

static void set_keys(struct aes_gcm *g, uint8_t iv[12], const uint8_t secret[32]) {
    uint8_t key[16];
    hkdf_expand_label(secret, "key", 0, 0, key, 16);
    hkdf_expand_label(secret, "iv", 0, 0, iv, 12);
    aes_gcm_init(g, key);
}

static int read_record(struct tls *t, int timeout_ms) {
    if (read_exact(t, t->record, 5, timeout_ms))
        return -1;
    int type = t->record[0];
    int len = t->record[3] << 8 | t->record[4];
    if (len > RECORD_MAX || read_exact(t, t->record + 5, (uint64_t)len, timeout_ms))
        return -1;
    if (type == 20) {
        t->plain_len = 0;
        t->plain_type = 20;
        return 0;
    }
    if (!t->encrypted_rx || type != 23) {
        memcpy(t->plain, t->record + 5, (uint64_t)len);
        t->plain_len = len;
        t->plain_pos = 0;
        t->plain_type = type;
        return 0;
    }
    uint8_t n[12];
    nonce(t->rx_iv, t->rx_seq++, n);
    if (aes_gcm_open(&t->rx, n, t->record, 5, t->record + 5, (uint64_t)len, t->plain))
        return -2;
    int plain = len - 16;
    while (plain > 0 && t->plain[plain - 1] == 0)
        plain--;
    if (plain <= 0)
        return -2;
    t->plain_type = t->plain[plain - 1];
    t->plain_len = plain - 1;
    t->plain_pos = 0;
    return 0;
}

static int send_record(struct tls *t, int type, const uint8_t *data, uint64_t len, int encrypt) {
    uint8_t *r = t->out;
    if (!encrypt) {
        r[0] = (uint8_t)type;
        r[1] = 3;
        r[2] = type == 22 ? 1 : 3;
        r[3] = (uint8_t)(len >> 8);
        r[4] = (uint8_t)len;
        memcpy(r + 5, data, len);
        return write_all(t, r, 5 + len);
    }
    uint64_t inner = len + 1, total = inner + 16;
    uint8_t *plain = t->scratch;
    memcpy(plain, data, len);
    plain[len] = (uint8_t)type;
    r[0] = 23;
    r[1] = 3;
    r[2] = 3;
    r[3] = (uint8_t)(total >> 8);
    r[4] = (uint8_t)total;
    uint8_t n[12];
    nonce(t->tx_iv, t->tx_seq++, n);
    aes_gcm_seal(&t->tx, n, r, 5, plain, inner, r + 5);
    return write_all(t, r, 5 + total);
}

static void put16(uint8_t *p, int v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static int is_address(const char *host) {
    for (const char *c = host; *c; c++)
        if ((*c < '0' || *c > '9') && *c != '.')
            return 0;
    return 1;
}

static int client_hello(uint8_t *m, const char *host, const uint8_t pub[32]) {
    static const uint8_t sigs[] = { 0x04, 0x03, 0x08, 0x04, 0x04, 0x01, 0x05, 0x03, 0x08, 0x05,
                                    0x05, 0x01, 0x08, 0x06, 0x06, 0x01, 0x08, 0x07, 0x02, 0x01 };
    int n = 4;
    m[n++] = 3;
    m[n++] = 3;
    random_bytes(m + n, 32);
    n += 32;
    m[n++] = 32;
    random_bytes(m + n, 32);
    n += 32;
    put16(m + n, 2);
    m[n + 2] = 0x13;
    m[n + 3] = 0x01;
    n += 4;
    m[n++] = 1;
    m[n++] = 0;
    int ext = n;
    n += 2;
    int hl = (int)strlen(host);
    if (!is_address(host) && hl < 200) {
        put16(m + n, 0);
        put16(m + n + 2, hl + 5);
        put16(m + n + 4, hl + 3);
        m[n + 6] = 0;
        put16(m + n + 7, hl);
        memcpy(m + n + 9, host, (uint64_t)hl);
        n += 9 + hl;
    }
    static const uint8_t groups[] = { 0x00, 0x0a, 0x00, 0x04, 0x00, 0x02, 0x00, 0x1d };
    memcpy(m + n, groups, sizeof groups);
    n += sizeof groups;
    put16(m + n, 13);
    put16(m + n + 2, (int)sizeof sigs + 2);
    put16(m + n + 4, (int)sizeof sigs);
    memcpy(m + n + 6, sigs, sizeof sigs);
    n += 6 + (int)sizeof sigs;
    static const uint8_t versions[] = { 0x00, 0x2b, 0x00, 0x03, 0x02, 0x03, 0x04 };
    memcpy(m + n, versions, sizeof versions);
    n += sizeof versions;
    static const uint8_t modes[] = { 0x00, 0x2d, 0x00, 0x02, 0x01, 0x01 };
    memcpy(m + n, modes, sizeof modes);
    n += sizeof modes;
    put16(m + n, 51);
    put16(m + n + 2, 38);
    put16(m + n + 4, 36);
    put16(m + n + 6, 0x001d);
    put16(m + n + 8, 32);
    memcpy(m + n + 10, pub, 32);
    n += 42;
    put16(m + ext, n - ext - 2);
    m[0] = 1;
    m[1] = (uint8_t)((n - 4) >> 16);
    m[2] = (uint8_t)((n - 4) >> 8);
    m[3] = (uint8_t)(n - 4);
    return n;
}

static int server_hello(const uint8_t *m, int len, uint8_t key[32]) {
    static const uint8_t retry[32] = { 0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C,
                                       0x02, 0x1E, 0x65, 0xB8, 0x91, 0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB,
                                       0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C };
    if (len < 4 + 38 || m[0] != 2)
        return -1;
    if (memcmp(m + 6, retry, 32) == 0)
        return -2;
    int n = 4 + 2 + 32;
    n += 1 + m[n];
    if (n + 3 > len || m[n] != 0x13 || m[n + 1] != 0x01)
        return -3;
    n += 3;
    if (n + 2 > len)
        return -1;
    int end = n + 2 + (m[n] << 8 | m[n + 1]);
    n += 2;
    int found = 0, tls13 = 0;
    while (n + 4 <= end && end <= len) {
        int type = m[n] << 8 | m[n + 1], size = m[n + 2] << 8 | m[n + 3];
        const uint8_t *d = m + n + 4;
        if (type == 51 && size >= 36 && (d[0] << 8 | d[1]) == 0x001d && (d[2] << 8 | d[3]) == 32) {
            memcpy(key, d + 4, 32);
            found = 1;
        } else if (type == 43 && size == 2 && d[0] == 3 && d[1] == 4) {
            tls13 = 1;
        }
        n += 4 + size;
    }
    return found && tls13 ? 0 : -4;
}

static void transcript_hash(const struct sha256_ctx *c, uint8_t out[32]) {
    struct sha256_ctx copy = *c;
    sha256_final(&copy, out);
}

struct tls *tls_connect(int sock, const char *host, char *error, int error_size) {
    struct tls *t = malloc(sizeof *t);
    uint8_t *hs = malloc(HANDSHAKE_MAX);
    if (!t || !hs) {
        free(t);
        free(hs);
        fail(error, error_size, "out of memory");
        return 0;
    }
    memset(t, 0, sizeof *t);
    t->sock = sock;
    uint8_t priv[32], pub[32], base[32] = { 9 };
    random_bytes(priv, 32);
    x25519(pub, priv, base);
    struct sha256_ctx th;
    sha256_init(&th);
    int n = client_hello(hs, host, pub);
    sha256_update(&th, hs, (uint64_t)n);
    const char *why = 0;
    if (send_record(t, 22, hs, (uint64_t)n, 0)) {
        why = "could not send the TLS hello";
        goto out;
    }
    uint8_t server_key[32];
    for (;;) {
        if (read_record(t, 10000)) {
            why = "no TLS answer from the server";
            goto out;
        }
        if (t->plain_type == 21) {
            why = "the server refused the TLS connection";
            goto out;
        }
        if (t->plain_type != 22)
            continue;
        int len = t->plain_len;
        int r = server_hello(t->plain, len, server_key);
        if (r == -2) {
            why = "the server needs a key exchange that is not supported";
            goto out;
        }
        if (r) {
            why = "the server does not support TLS 1.3 with AES-128-GCM";
            goto out;
        }
        sha256_update(&th, t->plain, (uint64_t)len);
        break;
    }
    uint8_t shared[32], zero[32], empty[32], early[32], derived[32], secret[32], c_hs[32], s_hs[32], hash[32];
    x25519(shared, priv, server_key);
    memset(zero, 0, 32);
    sha256("", 0, empty);
    hkdf_extract(0, 0, zero, 32, early);
    hkdf_expand_label(early, "derived", empty, 32, derived, 32);
    hkdf_extract(derived, 32, shared, 32, secret);
    transcript_hash(&th, hash);
    hkdf_expand_label(secret, "c hs traffic", hash, 32, c_hs, 32);
    hkdf_expand_label(secret, "s hs traffic", hash, 32, s_hs, 32);
    set_keys(&t->rx, t->rx_iv, s_hs);
    set_keys(&t->tx, t->tx_iv, c_hs);
    t->encrypted_rx = 1;
    int have = 0, done = 0;
    while (!done) {
        int r = read_record(t, 10000);
        if (r) {
            why = r == -2 ? "a TLS record failed its integrity check" : "the TLS handshake stopped";
            goto out;
        }
        if (t->plain_type == 20)
            continue;
        if (t->plain_type == 21) {
            why = "the server sent a TLS alert";
            goto out;
        }
        if (t->plain_type != 22 || have + t->plain_len > HANDSHAKE_MAX) {
            why = "unexpected data during the TLS handshake";
            goto out;
        }
        memcpy(hs + have, t->plain, (uint64_t)t->plain_len);
        have += t->plain_len;
        int used = 0;
        while (have - used >= 4) {
            int type = hs[used], len = hs[used + 1] << 16 | hs[used + 2] << 8 | hs[used + 3];
            if (have - used < 4 + len)
                break;
            if (type == 13) {
                why = "the server asks for a client certificate";
                goto out;
            }
            if (type == 20) {
                uint8_t key[32], expect[32];
                transcript_hash(&th, hash);
                hkdf_expand_label(s_hs, "finished", 0, 0, key, 32);
                hmac_sha256(key, 32, hash, 32, expect);
                if (len != 32 || memcmp(expect, hs + used + 4, 32) != 0) {
                    why = "the server's TLS Finished message is wrong";
                    goto out;
                }
                done = 1;
            }
            sha256_update(&th, hs + used, (uint64_t)(4 + len));
            used += 4 + len;
            if (done)
                break;
        }
        memmove(hs, hs + used, (uint64_t)(have - used));
        have -= used;
    }
    uint8_t master[32], c_ap[32], s_ap[32], fin_key[32], fin[4 + 32];
    transcript_hash(&th, hash);
    hkdf_expand_label(secret, "derived", empty, 32, derived, 32);
    hkdf_extract(derived, 32, zero, 32, master);
    hkdf_expand_label(master, "c ap traffic", hash, 32, c_ap, 32);
    hkdf_expand_label(master, "s ap traffic", hash, 32, s_ap, 32);
    hkdf_expand_label(c_hs, "finished", 0, 0, fin_key, 32);
    fin[0] = 20;
    fin[1] = fin[2] = 0;
    fin[3] = 32;
    hmac_sha256(fin_key, 32, hash, 32, fin + 4);
    static const uint8_t ccs = 1;
    if (send_record(t, 20, &ccs, 1, 0) || send_record(t, 22, fin, sizeof fin, 1)) {
        why = "could not finish the TLS handshake";
        goto out;
    }
    set_keys(&t->rx, t->rx_iv, s_ap);
    set_keys(&t->tx, t->tx_iv, c_ap);
    t->rx_seq = t->tx_seq = 0;
    t->plain_len = t->plain_pos = 0;
out:
    memset(priv, 0, sizeof priv);
    free(hs);
    if (why) {
        fail(error, error_size, why);
        free(t);
        return 0;
    }
    return t;
}

int64_t tls_send(struct tls *t, const void *buf, uint64_t len) {
    const uint8_t *p = buf;
    uint64_t done = 0;
    while (done < len) {
        uint64_t n = len - done > 16000 ? 16000 : len - done;
        if (send_record(t, 23, p + done, n, 1))
            return done ? (int64_t)done : -1;
        done += n;
    }
    return (int64_t)len;
}

int64_t tls_recv(struct tls *t, void *buf, uint64_t len, int timeout_ms) {
    while (!t->closed && (t->plain_type != 23 || t->plain_pos >= t->plain_len)) {
        int r = read_record(t, timeout_ms);
        if (r)
            return r == -2 || t->closed ? -1 : 0;
        if (t->plain_type == 21) {
            t->closed = 1;
            return 0;
        }
    }
    if (t->closed)
        return 0;
    uint64_t n = (uint64_t)(t->plain_len - t->plain_pos);
    if (n > len)
        n = len;
    memcpy(buf, t->plain + t->plain_pos, n);
    t->plain_pos += (int)n;
    return (int64_t)n;
}

void tls_close(struct tls *t) {
    if (!t)
        return;
    static const uint8_t notify[2] = { 1, 0 };
    send_record(t, 21, notify, 2, 1);
    free(t);
}
